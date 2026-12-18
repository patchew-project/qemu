/*
 * PCA955X I2C LED blinker and I/O expanders
 *
 *     https://www.nxp.com/docs/en/application-note/AN264.pdf
 *     https://www.nxp.com/docs/en/data-sheet/PCA9552.pdf
 *     https://www.nxp.com/docs/en/data-sheet/PCA9555.pdf
 *     https://www.nxp.com/docs/en/data-sheet/PCA9535_PCA9535C.pdf
 *
 * Copyright (c) 2017-2018, IBM Corporation.
 * Copyright (c) 2020 Philippe Mathieu-Daudé
 *
 * This work is licensed under the terms of the GNU GPL, version 2 or
 * later. See the COPYING file in the top-level directory.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/bitops.h"
#include "hw/core/qdev-properties.h"
#include "hw/i2c/i2c.h"
#include "hw/gpio/pca9552.h"
#include "hw/gpio/pca9552_regs.h"
#include "hw/core/irq.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qapi/qapi-builtin-type-infos.h"
#include "qapi/visitor.h"
#include "trace.h"
#include "qom/object.h"

#define PCA95XX_NR_REGS 10
#define PCA95XX_PIN_COUNT_MAX 16

OBJECT_DECLARE_TYPE(PCA95xxState, PCA95xxClass, PCA95XX)

struct PCA95xxState {
    /*< private >*/
    I2CSlave parent_obj;
    /*< public >*/

    uint8_t len;
    uint8_t pointer;

    uint8_t regs[PCA95XX_NR_REGS];
    uint8_t regs_stride;
    qemu_irq gpio_out[PCA95XX_PIN_COUNT_MAX];
    uint8_t ext_state[PCA95XX_PIN_COUNT_MAX];
    char *description; /* For debugging purpose only */
    bool hw_dir; /* Honor pin direction: legacy PCA9554/9536 only */
};

struct PCA95xxClass {
    /*< private >*/
    I2CSlaveClass parent_class;
    /*< public >*/
    void (*autoinc)(PCA95xxState *s);
    uint8_t (*read_reg)(PCA95xxState *s, uint8_t reg);
    void (*write_reg)(PCA95xxState *s, uint8_t reg, uint8_t data);
    void (*update_pin_input)(PCA95xxState *s);

    uint8_t pin_count;
    uint8_t max_reg;
};

/*
 * Note:  The LED_ON and LED_OFF configuration values for the PCA955X
 *        chips are the reverse of the PCA953X family of chips.
 */
#define PCA95XX_LED_ON   0x0
#define PCA95XX_LED_OFF  0x1
#define PCA95XX_LED_PWM0 0x2
#define PCA95XX_LED_PWM1 0x3
#define PCA95XX_PIN_LOW  0x0
#define PCA95XX_PIN_HIZ  0x1

static const char *led_state[] = {"on", "off", "pwm0", "pwm1"};
static const char *pin_state[] = {"low", "high"};

static uint8_t pca95xx_led_pin_get_config(PCA95xxState *s, int pin)
{
    uint8_t reg   = PCA9552_LS0 + (pin / 4);
    uint8_t shift = (pin % 4) << 1;

    return extract32(s->regs[reg], shift, 2);
}

/* Return the offset of PCA95XXReg in regs */
static uint8_t pca95xx_get_regs_offset(PCA95xxState *s, PCA95XXReg reg)
{
    return reg * s->regs_stride;
}

/* Return INPUT status (bit #N belongs to GPIO #N) */
static uint16_t pca95xx_pins_get_status(PCA95xxState *s)
{
    uint16_t val = 0;
    int i;

    for (i = s->regs_stride - 1; i >= 0; i--) {
        uint8_t reg = pca95xx_get_regs_offset(s, PCA95XX_INPUT0) + i;
        val <<= 8;
        val |= s->regs[reg];
    }

    return val;
}

static void pca95xx_display_pins_status(PCA95xxState *s,
                                        uint16_t previous_pins_status)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);
    uint16_t pins_status, pins_changed;
    int i;

    pins_status = pca95xx_pins_get_status(s);
    pins_changed = previous_pins_status ^ pins_status;
    if (!pins_changed) {
        return;
    }
    if (trace_event_get_state_backends(TRACE_PCA95XX_GPIO_STATUS)) {
        char buf[PCA95XX_PIN_COUNT_MAX + 1];

        for (i = 0; i < k->pin_count; i++) {
            if (extract32(pins_status, i, 1)) {
                buf[i] = '*';
            } else {
                buf[i] = '.';
            }
        }
        buf[i] = '\0';
        trace_pca95xx_gpio_status(s->description, k->pin_count - 1, buf);
    }
    if (trace_event_get_state_backends(TRACE_PCA95XX_GPIO_CHANGE)) {
        for (i = 0; i < k->pin_count; i++) {
            if (extract32(pins_changed, i, 1)) {
                unsigned new_state = extract32(pins_status, i, 1);

                /*
                 * We display the state using the PCA logic ("active-high").
                 * This is not the state of the LED, which signal might be
                 * wired "active-low" on the board.
                 */
                trace_pca95xx_gpio_change(s->description, i,
                                          !new_state, new_state);
            }
        }
    }
}

static void pca95xx_led_update_pin_input(PCA95xxState *s)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);
    int i;

    for (i = 0; i < k->pin_count; i++) {
        uint8_t input_reg = pca95xx_get_regs_offset(s, PCA95XX_INPUT0) +
                            (i / 8);
        uint8_t bit_mask = 1 << (i % 8);
        uint8_t old_value = s->regs[input_reg] & bit_mask;
        uint8_t new_value;

        /* PCA9552: LED control behavior */
        uint8_t config = pca95xx_led_pin_get_config(s, i);

        switch (config) {
        case PCA95XX_LED_ON:
            /* Pin is set to 0V to turn on LED */
            s->regs[input_reg] &= ~bit_mask;
            break;
        case PCA95XX_LED_OFF:
            /*
             * Pin is set to Hi-Z to turn off LED and
             * pullup sets it to a logical 1 unless
             * external device drives it low.
             */
            if (s->ext_state[i] == PCA95XX_PIN_LOW) {
                s->regs[input_reg] &= ~bit_mask;
            } else {
                s->regs[input_reg] |=  bit_mask;
            }
            break;
        case PCA95XX_LED_PWM0:
        case PCA95XX_LED_PWM1:
            /* TODO */
        default:
            break;
        }

        /* update irq state only if pin state changed */
        new_value = s->regs[input_reg] & bit_mask;
        if (new_value != old_value) {
            qemu_set_irq(s->gpio_out[i], !!new_value);
        }
    }
}

static void pca95xx_gpio_update_pin_input(PCA95xxState *s)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);
    int i;

    for (i = 0; i < k->pin_count; i++) {
        uint8_t input_reg = pca95xx_get_regs_offset(s, PCA95XX_INPUT0) +
                            (i / 8);
        uint8_t bit_mask = 1 << (i % 8);
        uint8_t old_value = s->regs[input_reg] & bit_mask;
        uint8_t new_value;

        /* PCA9535: Simple GPIO behavior */
        uint8_t config_reg = pca95xx_get_regs_offset(s, PCA95XX_CONFIG0) +
                             (i / 8);
        uint8_t output_reg = pca95xx_get_regs_offset(s, PCA95XX_OUTPUT0) +
                             (i / 8);

        /*
         * The input register holds the raw pin logic level; the
         * polarity inversion register is only applied when the input
         * port is read (see pca95xx_gpio_read_reg()).
         */
        if (s->regs[config_reg] & bit_mask) {
            /* Input mode - reflect external state */
            if (s->ext_state[i] == PCA95XX_PIN_LOW) {
                s->regs[input_reg] &= ~bit_mask;
            } else {
                s->regs[input_reg] |= bit_mask;
            }
        } else {
            /* Output mode - reflect output register value */
            s->regs[input_reg] = (s->regs[input_reg] & ~bit_mask) |
                                 (s->regs[output_reg] & bit_mask);
        }

        /* update irq state only if pin state changed */
        new_value = s->regs[input_reg] & bit_mask;
        if (new_value != old_value) {
            qemu_set_irq(s->gpio_out[i], !!new_value);
        }
    }
}

static uint8_t pca95xx_read(PCA95xxState *s, uint8_t reg)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);

    if (reg > k->max_reg) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: unexpected read to register %d\n",
                      __func__, reg);
        return 0xFF;
    }

    return k->read_reg(s, reg);
}

static void pca95xx_write(PCA95xxState *s, uint8_t reg, uint8_t data)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);

    if (reg > k->max_reg) {
        qemu_log_mask(LOG_GUEST_ERROR, "%s: unexpected write to register %d\n",
                      __func__, reg);
        return;
    }

    k->write_reg(s, reg, data);
}

static void pca95xx_led_autoinc(PCA95xxState *s)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);

    /*
     * The LED variant auto-increments only when the AI bit (bit 4) is set in
     * the command byte, rolling over to 0 once the maximum register address is
     * reached.
     */
    if (s->pointer != 0xFF && s->pointer & PCA9552_AUTOINC) {
        uint8_t reg = s->pointer & 0xf;

        reg = (reg + 1) % (k->max_reg + 1);
        s->pointer = reg | PCA9552_AUTOINC;
    }
}

static void pca95xx_gpio_autoinc(PCA95xxState *s)
{
    /*
     * The GPIO variants auto-increment on every access, toggling bit 0 so the
     * pointer stays within the addressed register pair
     * (input/output/polarity/config), as specified by their datasheet.
     */
    s->pointer ^= 0x1;
}

/*
 * The LED variant addresses its registers with a 4-bit command field, while
 * the GPIO variants only decode 3 bits (the command wraps into the 8-register
 * window).
 */
static inline uint8_t pca95xx_cmd_reg(PCA95xxState *s)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);

    return s->pointer & (pow2ceil(k->max_reg) - 1);
}

static uint8_t pca95xx_recv(I2CSlave *i2c)
{
    PCA95xxState *s = PCA95XX(i2c);
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);
    uint8_t ret;

    ret = pca95xx_read(s, pca95xx_cmd_reg(s));
    if (k->autoinc) {
        k->autoinc(s);
    }

    return ret;
}

static int pca95xx_send(I2CSlave *i2c, uint8_t data)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(i2c);
    PCA95xxState *s = PCA95XX(i2c);

    /* First byte sent by is the register address */
    if (s->len == 0) {
        s->pointer = data;
        s->len++;
    } else {
        pca95xx_write(s, pca95xx_cmd_reg(s), data);
        if (k->autoinc) {
            k->autoinc(s);
        }
    }

    return 0;
}

static int pca95xx_event(I2CSlave *i2c, enum i2c_event event)
{
    PCA95xxState *s = PCA95XX(i2c);

    s->len = 0;
    return 0;
}

static uint8_t pca95xx_led_read_reg(PCA95xxState *s, uint8_t reg)
{
    /*
     * From the Specs:
     *
     *     Important Note: When a Read sequence is initiated and the
     *     AI bit is set to Logic Level 1, the Read Sequence MUST
     *     start by a register different from 0.
     *
     * I don't know what should be done in this case, so throw an
     * error.
     */
    if (s->pointer == PCA9552_AUTOINC) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: Autoincrement read starting with register 0\n",
                      __func__);
    }

    return s->regs[reg];
}

static void pca95xx_led_write_reg(PCA95xxState *s, uint8_t reg, uint8_t data)
{
    /* Handle read-only registers */
    if (reg == PCA9552_INPUT0 || reg == PCA9552_INPUT1) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: unexpected write to read-only register %d\n",
                      __func__, reg);
        return;
    }

    s->regs[reg] = data;

    /* PCA9552: Update on LED selector register writes */
    if (reg >= PCA9552_LS0 && reg <= PCA9552_LS3) {
        uint16_t pins_status = pca95xx_pins_get_status(s);
        PCA95xxClass *k = PCA95XX_GET_CLASS(s);

        k->update_pin_input(s);
        pca95xx_display_pins_status(s, pins_status);
    }
}

static void pca95xx_get_led(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);
    int led, rc, reg;
    uint8_t state;

    rc = sscanf(name, "led%2d", &led);
    if (rc != 1) {
        error_setg(errp, "%s: error reading %s", __func__, name);
        return;
    }
    if (led < 0 || led >= k->pin_count) {
        error_setg(errp, "%s: invalid led %s", __func__, name);
        return;
    }
    /*
     * Get the LSx register as the qom interface should expose the device
     * state, not the modeled 'input line' behaviour which would come from
     * reading the INPUTx reg
     */
    reg = PCA9552_LS0 + led / 4;
    state = (pca95xx_read(s, reg) >> ((led % 4) * 2)) & 0x3;
    visit_type_str(v, name, (char **)&led_state[state], errp);
}

/*
 * Return an LED selector register value based on an existing one, with
 * the appropriate 2-bit state value set for the given LED number (0-3).
 */
static inline uint8_t pca95xx_ledsel(uint8_t oldval, int led_num, int state)
{
        return (oldval & (~(0x3 << (led_num << 1)))) |
                ((state & 0x3) << (led_num << 1));
}

static void pca95xx_set_led(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);
    int led, rc, reg, val;
    uint8_t state;
    g_autofree char *state_str = NULL;

    if (!visit_type_str(v, name, &state_str, errp)) {
        return;
    }
    rc = sscanf(name, "led%2d", &led);
    if (rc != 1) {
        error_setg(errp, "%s: error reading %s", __func__, name);
        return;
    }
    if (led < 0 || led >= k->pin_count) {
        error_setg(errp, "%s: invalid led %s", __func__, name);
        return;
    }

    for (state = 0; state < ARRAY_SIZE(led_state); state++) {
        if (!strcmp(state_str, led_state[state])) {
            break;
        }
    }
    if (state >= ARRAY_SIZE(led_state)) {
        error_setg(errp, "%s invalid led state %s", __func__, state_str);
        return;
    }

    reg = PCA9552_LS0 + led / 4;
    val = pca95xx_read(s, reg);
    val = pca95xx_ledsel(val, led % 4, state);
    pca95xx_write(s, reg, val);
}

static void pca95xx_set_ext_state(PCA95xxState *s, int pin, int level);

static uint8_t pca95xx_gpio_read_reg(PCA95xxState *s, uint8_t reg)
{
    /*
     * On the GPIO variants, reading an input port returns the raw pin
     * levels XORed with the polarity inversion register, as specified by
     * the datasheet.
     */
    if (reg >= pca95xx_get_regs_offset(s, PCA95XX_INPUT0) &&
            reg < pca95xx_get_regs_offset(s, PCA95XX_INPUT0) +
            s->regs_stride) {
        uint8_t offset = reg - pca95xx_get_regs_offset(s, PCA95XX_INPUT0);
        uint8_t polarity_reg = pca95xx_get_regs_offset(s, PCA95XX_POLARITY0) +
                               offset;

        return s->regs[reg] ^ s->regs[polarity_reg];
    }

    return s->regs[reg];
}

static void pca95xx_gpio_write_reg(PCA95xxState *s, uint8_t reg, uint8_t data)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);
    uint8_t pin_mask;

    /* Handle read-only registers */
    if (reg >= pca95xx_get_regs_offset(s, PCA95XX_INPUT0) &&
            reg < pca95xx_get_regs_offset(s, PCA95XX_INPUT0) +
            s->regs_stride) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "%s: unexpected write to read-only register %d\n",
                      __func__, reg);
        return;
    }

    /* Variants narrower than 8 bits ignore the unimplemented upper pins. */
    pin_mask = (1 << k->pin_count) - 1;
    data &= pin_mask;

    s->regs[reg] = data;

    /* PCA9535: Update on OUTPUT, POLARITY, or CONFIG register writes */
    if (reg >= pca95xx_get_regs_offset(s, PCA95XX_OUTPUT0) &&
            reg < pca95xx_get_regs_offset(s, PCA95XX_CONFIG0) +
            s->regs_stride) {
        uint16_t pins_status = pca95xx_pins_get_status(s);

        k->update_pin_input(s);
        pca95xx_display_pins_status(s, pins_status);
    }
}

static void pca95xx_get_pin(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);
    int pin, rc;
    uint8_t input_reg, state;

    rc = sscanf(name, "pin%2d", &pin);
    if (rc != 1) {
        error_setg(errp, "%s: error reading %s", __func__, name);
        return;
    }
    if (pin < 0 || pin >= k->pin_count) {
        error_setg(errp, "%s invalid pin %s", __func__, name);
        return;
    }

    /*
     * Report the raw pin logic level; polarity inversion is a read-time
     * transform applied to the INPUT register, not to the pin state itself.
     */
    input_reg = pca95xx_get_regs_offset(s, PCA95XX_INPUT0) + (pin / 8);
    state = (s->regs[input_reg] >> (pin % 8)) & 0x1;
    visit_type_str(v, name, (char **)&pin_state[state], errp);
}

static void pca95xx_set_pin(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);
    int pin, rc;
    uint8_t state, config_reg;
    g_autofree char *state_str = NULL;

    if (!visit_type_str(v, name, &state_str, errp)) {
        return;
    }
    rc = sscanf(name, "pin%2d", &pin);
    if (rc != 1) {
        error_setg(errp, "%s: error reading %s", __func__, name);
        return;
    }
    if (pin < 0 || pin >= k->pin_count) {
        error_setg(errp, "%s invalid pin %s", __func__, name);
        return;
    }

    for (state = 0; state < ARRAY_SIZE(pin_state); state++) {
        if (!strcmp(state_str, pin_state[state])) {
            break;
        }
    }
    if (state >= ARRAY_SIZE(pin_state)) {
        error_setg(errp, "%s invalid pin state %s", __func__, state_str);
        return;
    }

    if (s->hw_dir) {
        /* Only input-configured pins can be driven by an external device. */
        config_reg = pca95xx_get_regs_offset(s, PCA95XX_CONFIG0) + (pin / 8);
        if (!((s->regs[config_reg] >> (pin % 8)) & 0x1)) {
            qemu_log_mask(LOG_UNIMP,
                          "%s: pin %d is configured as output, ignoring set\n",
                          s->description, pin);
            return;
        }

        pca95xx_set_ext_state(s, pin, state != PCA95XX_PIN_LOW);
    } else {
        /* Legacy buggy PCA9554/PCA9536 behavior: force output mode and drive */
        /* First, modify the output register bit */
        uint8_t output_reg = pca95xx_get_regs_offset(s, PCA95XX_OUTPUT0) +
                             (pin / 8);
        uint8_t val = s->regs[output_reg];
        uint8_t mask = 0x1 << (pin % 8);
        if (state == PCA95XX_PIN_LOW) {
            val &= ~(mask);
        } else {
            val |= mask;
        }
        pca95xx_write(s, output_reg, val);

        /* Then, clear the config register bit for output mode */
        config_reg = pca95xx_get_regs_offset(s, PCA95XX_CONFIG0) + (pin / 8);
        val = s->regs[config_reg];
        val &= ~mask;
        pca95xx_write(s, config_reg, val);
    }
}

static const VMStateDescription pca9552_vmstate = {
    .name = "PCA9552",
    .version_id = 0,
    .minimum_version_id = 0,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT8(len, PCA95xxState),
        VMSTATE_UINT8(pointer, PCA95xxState),
        VMSTATE_UINT8_ARRAY(regs, PCA95xxState, PCA95XX_NR_REGS),
        VMSTATE_UINT8_ARRAY(ext_state, PCA95xxState, PCA95XX_PIN_COUNT_MAX),
        VMSTATE_I2C_SLAVE(parent_obj, PCA95xxState),
        VMSTATE_END_OF_LIST()
    }
};

static void pca9552_reset_hold(Object *obj, ResetType type)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);

    s->regs[PCA9552_PSC0] = 0xFF;
    s->regs[PCA9552_PWM0] = 0x80;
    s->regs[PCA9552_PSC1] = 0xFF;
    s->regs[PCA9552_PWM1] = 0x80;
    s->regs[PCA9552_LS0] = 0x55; /* all OFF */
    s->regs[PCA9552_LS1] = 0x55;
    s->regs[PCA9552_LS2] = 0x55;
    s->regs[PCA9552_LS3] = 0x55;

    memset(s->ext_state, PCA95XX_PIN_HIZ, PCA95XX_PIN_COUNT_MAX);
    k->update_pin_input(s);

    s->pointer = 0xFF;
    s->len = 0;
}

#define PCA9554_PIN_COUNT 8
#define PCA9554_NR_REGS 4

/*
 * PCA9554/PCA9536 were previously separate implementations with different
 * array sizes: preserve this to ensure migration compatibility.
 */
static const VMStateDescription pca9554_vmstate = {
    .name = "PCA9554",
    .version_id = 0,
    .minimum_version_id = 0,
    .fields = (VMStateField[]) {
        VMSTATE_UINT8(len, PCA95xxState),
        VMSTATE_UINT8(pointer, PCA95xxState),
        VMSTATE_UINT8_SUB_ARRAY(regs, PCA95xxState, 0, PCA9554_NR_REGS),
        VMSTATE_UINT8_SUB_ARRAY(ext_state, PCA95xxState, 0, PCA9554_PIN_COUNT),
        VMSTATE_I2C_SLAVE(parent_obj, PCA95xxState),
        VMSTATE_END_OF_LIST()
    }
};

static void pca9554_reset_hold(Object *obj, ResetType type)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);
    uint8_t pin_mask = (1 << k->pin_count) - 1;

    s->regs[PCA9554_INPUT] = pin_mask;
    s->regs[PCA9554_OUTPUT] = pin_mask;
    s->regs[PCA9554_POLARITY] = 0x0; /* No pins are inverted */
    s->regs[PCA9554_CONFIG] = pin_mask; /* All pins are inputs */

    memset(s->ext_state, PCA95XX_PIN_HIZ, k->pin_count);
    k->update_pin_input(s);

    s->pointer = 0;
    s->len = 0;
}

static void pca9535_reset_hold(Object *obj, ResetType type)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);
    PCA95xxState *s = PCA95XX(obj);

    s->regs[PCA9535_INPUT0] = 0xFF;   /* All inputs high (pull-ups) */
    s->regs[PCA9535_INPUT1] = 0xFF;   /* All inputs high (pull-ups) */
    s->regs[PCA9535_OUTPUT0] = 0xFF;  /* All outputs high */
    s->regs[PCA9535_OUTPUT1] = 0xFF;  /* All outputs high */
    s->regs[PCA9535_POLARITY0] = 0x00; /* No polarity inversion */
    s->regs[PCA9535_POLARITY1] = 0x00; /* No polarity inversion */
    s->regs[PCA9535_CONFIG0] = 0xFF;  /* All pins as inputs */
    s->regs[PCA9535_CONFIG1] = 0xFF;  /* All pins as inputs */

    memset(s->ext_state, PCA95XX_PIN_HIZ, PCA95XX_PIN_COUNT_MAX);
    k->update_pin_input(s);

    s->pointer = 0xFF;
    s->len = 0;
}

/* Return the stride in bytes for each register */
static uint8_t pca95xx_get_regs_stride(PCA95xxState *s)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);

    return (k->pin_count + 7) / 8;
}

static void pca95xx_init(Object *obj)
{
    PCA95xxState *s = PCA95XX(obj);

    s->regs_stride = pca95xx_get_regs_stride(s);
}

static void pca95xx_led_init(Object *obj)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);

    assert(k->pin_count <= PCA95XX_PIN_COUNT_MAX);
    for (int ix = 0; ix < k->pin_count; ix++) {
        char *name;

        /* LED variant: expose the LED selector state as led%d. */
        name = g_strdup_printf("led%d", ix);
        object_property_add(obj, name, "str", &str_type_info,
                            pca95xx_get_led, pca95xx_set_led, NULL, NULL);
        g_free(name);
    }
}

static void pca95xx_gpio_init(Object *obj)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(obj);

    assert(k->pin_count <= PCA95XX_PIN_COUNT_MAX);
    for (int ix = 0; ix < k->pin_count; ix++) {
        char *name;

        /* GPIO variant: expose the pin logic level as pin%d. */
        name = g_strdup_printf("pin%d", ix);
        object_property_add(obj, name, "str", &str_type_info,
                            pca95xx_get_pin, pca95xx_set_pin, NULL, NULL);
        g_free(name);
    }
}

static void pca95xx_set_ext_state(PCA95xxState *s, int pin, int level)
{
    if (s->ext_state[pin] != level) {
        uint16_t pins_status = pca95xx_pins_get_status(s);
        PCA95xxClass *k = PCA95XX_GET_CLASS(s);

        s->ext_state[pin] = level;
        k->update_pin_input(s);
        pca95xx_display_pins_status(s, pins_status);
    }
}

static void pca95xx_gpio_in_handler(void *opaque, int pin, int level)
{
    PCA95xxState *s = PCA95XX(opaque);
    PCA95xxClass *k = PCA95XX_GET_CLASS(s);

    assert((pin >= 0) && (pin < k->pin_count));
    pca95xx_set_ext_state(s, pin, level);
}

static void pca95xx_realize(DeviceState *dev, Error **errp)
{
    PCA95xxClass *k = PCA95XX_GET_CLASS(dev);
    PCA95xxState *s = PCA95XX(dev);

    /* For now, but this can be implemented in future */
    g_assert(k->pin_count <= 16);

    if (!s->description) {
        s->description = g_strdup(object_get_typename(OBJECT(dev)));
    }

    /*
     * If there is no hw-dir property (used for compatiblity with legacy
     * device implementations) then always use the real hardware behaviour
     * when writing to INPUT pins by setting hw_dir = true. The legacy
     * behaviour implemented when hw_dir = false should NEVER be enabled
     * for new devices.
     */
    if (!object_class_property_find(OBJECT_CLASS(k), "hw-dir")) {
        s->hw_dir = true;
    }

    qdev_init_gpio_out(dev, s->gpio_out, k->pin_count);
    qdev_init_gpio_in(dev, pca95xx_gpio_in_handler, k->pin_count);
}

static const Property pca95xx_properties[] = {
    DEFINE_PROP_STRING("description", PCA95xxState, description),
};

static void pca95xx_led_class_init(ObjectClass *oc)
{
    PCA95xxClass *pc = PCA95XX_CLASS(oc);

    pc->autoinc = pca95xx_led_autoinc;
    pc->max_reg = PCA9552_LS3;
    pc->read_reg = pca95xx_led_read_reg;
    pc->write_reg = pca95xx_led_write_reg;
    pc->update_pin_input = pca95xx_led_update_pin_input;
}

static void pca95xx_gpio_class_init(ObjectClass *oc)
{
    PCA95xxClass *pc = PCA95XX_CLASS(oc);

    pc->autoinc = pca95xx_gpio_autoinc;
    pc->max_reg = PCA9535_CONFIG1;
    pc->read_reg = pca95xx_gpio_read_reg;
    pc->write_reg = pca95xx_gpio_write_reg;
    pc->update_pin_input = pca95xx_gpio_update_pin_input;
}

static void pca95xx_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(oc);

    k->event = pca95xx_event;
    k->recv = pca95xx_recv;
    k->send = pca95xx_send;
    dc->realize = pca95xx_realize;
    device_class_set_props(dc, pca95xx_properties);
}

static void pca9552_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    ResettableClass *rc = RESETTABLE_CLASS(oc);
    PCA95xxClass *pc = PCA95XX_CLASS(oc);

    rc->phases.hold = pca9552_reset_hold;
    dc->vmsd = &pca9552_vmstate;

    pca95xx_led_class_init(oc);
    pc->pin_count = 16;
}

static void pca9554_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    ResettableClass *rc = RESETTABLE_CLASS(oc);
    PCA95xxClass *pc = PCA95XX_CLASS(oc);

    rc->phases.hold = pca9554_reset_hold;
    dc->vmsd = &pca9554_vmstate;

    pca95xx_gpio_class_init(oc);
    pc->autoinc = NULL; /* PCA9554 has no auto-inc */
    pc->pin_count = PCA9554_PIN_COUNT;
    pc->max_reg = PCA9554_CONFIG;

    /*
     * Only allow legacy buggy behaviour to be enabled on devices
     * where it was previously available.
     */
    object_class_property_add_bool_ptr(oc, "hw-dir",
                                       offsetof(PCA95xxState, hw_dir),
                                       OBJ_PROP_FLAG_READWRITE);
}

static void pca95x5_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    ResettableClass *rc = RESETTABLE_CLASS(oc);
    PCA95xxClass *pc = PCA95XX_CLASS(oc);

    rc->phases.hold = pca9535_reset_hold;
    dc->vmsd = &pca9552_vmstate;

    pca95xx_gpio_class_init(oc);
    pc->pin_count = 16;
}

#define PCA9536_PIN_COUNT 4

static void pca9536_class_init(ObjectClass *oc, const void *data)
{
    PCA95xxClass *pc = PCA95XX_CLASS(oc);

    pc->pin_count = PCA9536_PIN_COUNT;
}

static const TypeInfo pca95xx_types[] = {
    {
        .name          = TYPE_PCA95XX,
        .parent        = TYPE_I2C_SLAVE,
        .instance_init = pca95xx_init,
        .instance_size = sizeof(PCA95xxState),
        .class_init    = pca95xx_class_init,
        .class_size    = sizeof(PCA95xxClass),
        .abstract      = true,
    },
    {
        .name          = TYPE_PCA9552,
        .parent        = TYPE_PCA95XX,
        .instance_init = pca95xx_led_init,
        .class_init    = pca9552_class_init,
    },
    {
        .name          = TYPE_PCA9535,
        .parent        = TYPE_PCA95XX,
        .instance_init = pca95xx_gpio_init,
        .class_init    = pca95x5_class_init,
    },
    {
        .name          = TYPE_PCA9554,
        .parent        = TYPE_PCA95XX,
        .instance_init = pca95xx_gpio_init,
        .class_init    = pca9554_class_init,
    },
    {
        .name          = TYPE_PCA9555,
        .parent        = TYPE_PCA95XX,
        .instance_init = pca95xx_gpio_init,
        .class_init    = pca95x5_class_init,
    },
    {
        .name          = TYPE_PCA9536,
        .parent        = TYPE_PCA9554,
        .class_init    = pca9536_class_init,
    }
};

DEFINE_TYPES(pca95xx_types)
