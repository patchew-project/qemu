/*
 * SCSI sequential-access (tape) device emulation
 *
 * Copyright (c) 2026 Craig Lalley
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The medium is a host file in the SIMH ".tap" format: every data record
 * is a 32-bit little-endian length header, the record bytes, one pad byte
 * when the length is odd, and a copy of the length header as a trailer.
 * A filemark is a lone header word of 0x00000000, an erase gap a lone
 * 0xfffffffe, and 0xffffffff (or the end of the file) is end of medium.
 *
 * By default the drive identifies itself as an HP C1537A (DDS-3) with
 * firmware L708; the "vendor", "product" and "ver" properties override
 * that.
 */

#include "qemu/osdep.h"
#include <glib/gstdio.h>
#include "qapi/error.h"
#include "qemu/bswap.h"
#include "qemu/cutils.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "hw/scsi/scsi.h"
#include "scsi/constants.h"
#include "block/block-global-state.h"
#include "block/graph-lock.h"
#include "block/qapi.h"
#include "system/block-backend.h"
#include "hw/block/block.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "qom/object.h"
#include "trace.h"

#define TYPE_SCSI_TAPE "scsi-tape"
OBJECT_DECLARE_SIMPLE_TYPE(SCSITapeState, SCSI_TAPE)

/* 0 is variable-block mode */
#define SCSI_TAPE_DEFAULT_BLOCK_SIZE    0
#define SCSI_TAPE_MIN_BUFLEN            256
/* Largest record advertised by READ BLOCK LIMITS and variable transfers. */
#define SCSI_TAPE_MAX_BLOCK_LEN         (2 * MiB)
/* Largest transfer accepted for non-media commands. */
#define SCSI_TAPE_MAX_OTHER_XFER        (64 * KiB)

/* Fixed-format sense data bits that scsi_build_sense() leaves clear. */
#define SENSE_VALID                     0x80    /* byte 0 */
#define SENSE_FILEMARK                  0x80    /* byte 2 */
#define SENSE_EOM                       0x40    /* byte 2 */
#define SENSE_ILI                       0x20    /* byte 2 */
#define SENSE_INFO_OFFSET               3       /* bytes 3..6 */

/* SIMH .tap markers */
#define TAP_TAPEMARK                    0x00000000U
#define TAP_ERASE_GAP                   0xfffffffeU
#define TAP_END_MEDIUM                  0xffffffffU
#define TAP_LEN_MASK                    0x0fffffffU

#define SCSI_TAPE_DEFAULT_VENDOR        "HP"
#define SCSI_TAPE_DEFAULT_PRODUCT       "C1537A"
#define SCSI_TAPE_DEFAULT_VERSION       "L708"
#define SCSI_TAPE_INQUIRY_LEN           96

struct SCSITapeState {
    SCSIDevice qdev;

    /* Byte offset in the image of the next record header; 0 is BOP. */
    uint64_t pos;

    /* Block length used for fixed-mode transfers ("block-size"). */
    uint32_t block_size;
    /* Report EOM at every end of data ("eom-at-eod"). */
    bool eom_at_eod;

    /* Exact host-file byte length for raw and qcow2-over-file backends. */
    bool has_exact_len;
    uint64_t exact_len;

    /* A medium is present and the drive is loaded. */
    bool loaded;

    char *vendor;
    char *product;
    char *ver;
};

typedef struct SCSITapeReq {
    SCSIRequest req;
    uint8_t *buf;
    uint32_t buflen;
    /*
     * The command transfers data and then ends in CHECK CONDITION (a read
     * that stopped at a filemark, end of data or a length mismatch after
     * returning some bytes).  The sense data is built when the command is
     * parsed and the status is reported once the data phase is over.
     */
    bool deferred_check;
} SCSITapeReq;

/* .tap record layer */

typedef enum {
    TAP_REC_DATA,
    TAP_REC_FILEMARK,
    TAP_REC_ERASE_GAP,
    TAP_REC_END_MEDIUM,     /* end-of-medium marker or end of the file */
    TAP_REC_IOERR,
} SCSITapeRecKind;

static uint64_t scsi_tape_file_length(SCSITapeState *s)
{
    BlockBackend *blk = s->qdev.conf.blk;
    int64_t len;

    if (!blk || !blk_is_inserted(blk)) {
        return 0;
    }
    if (s->has_exact_len) {
        return s->exact_len;
    }
    len = blk_getlength(blk);
    return len < 0 ? 0 : (uint64_t)len;
}

static void scsi_tape_refresh_exact_length(SCSITapeState *s)
{
    BlockBackend *blk = s->qdev.conf.blk;
    BlockDriverState *bs;
    BlockDeviceInfo *info = NULL;
    GStatBuf st;

    s->has_exact_len = false;
    s->exact_len = 0;
    if (!blk || !blk_is_inserted(blk)) {
        return;
    }
    bs = blk_bs(blk);
    if (!bs) {
        return;
    }
    bdrv_graph_rdlock_main_loop();
    info = bdrv_block_device_info(blk, bs, false, NULL);
    bdrv_graph_rdunlock_main_loop();
    if (!info) {
        return;
    }
    if (info->drv && strcmp(info->drv, "raw") == 0 && info->file) {
        if (g_stat(info->file, &st) == 0 && S_ISREG(st.st_mode)) {
            s->has_exact_len = true;
            s->exact_len = (uint64_t)st.st_size;
        }
    } else if (info->drv && strcmp(info->drv, "qcow2") == 0 &&
               info->backing_file &&
               g_stat(info->backing_file, &st) == 0 &&
               S_ISREG(st.st_mode)) {
        s->has_exact_len = true;
        s->exact_len = (uint64_t)st.st_size;
    }
    qapi_free_BlockDeviceInfo(info);
}

/* Look at the record header at s->pos without moving. */
static SCSITapeRecKind scsi_tape_peek_record(SCSITapeState *s,
                                             uint32_t *data_len)
{
    BlockBackend *blk = s->qdev.conf.blk;
    uint64_t len = scsi_tape_file_length(s);
    uint8_t hdr[4];
    uint32_t raw;

    if (s->pos + 4 > len) {
        return TAP_REC_END_MEDIUM;
    }
    if (blk_pread(blk, s->pos, 4, hdr, 0) < 0) {
        return TAP_REC_IOERR;
    }
    raw = ldl_le_p(hdr);

    switch (raw) {
    case TAP_TAPEMARK:
        return TAP_REC_FILEMARK;
    case TAP_ERASE_GAP:
        return TAP_REC_ERASE_GAP;
    case TAP_END_MEDIUM:
        return TAP_REC_END_MEDIUM;
    default:
        *data_len = raw & TAP_LEN_MASK;
        return TAP_REC_DATA;
    }
}

/* Size of a data record on the medium: header, data, pad, trailer. */
static uint64_t scsi_tape_record_size(uint32_t data_len)
{
    return 4 + (uint64_t)data_len + (data_len & 1) + 4;
}

static void scsi_tape_skip_data(SCSITapeState *s, uint32_t data_len)
{
    s->pos += scsi_tape_record_size(data_len);
}

static void scsi_tape_skip_filemark(SCSITapeState *s)
{
    s->pos += 4;
}

static void scsi_tape_skip_gap(SCSITapeState *s)
{
    s->pos += 4;
}

/* Sense data */

static const SCSISense scsi_tape_sense_filemark = {
    .key = NO_SENSE, .asc = 0x00, .ascq = 0x01
};

static const SCSISense scsi_tape_sense_eod = {
    .key = BLANK_CHECK, .asc = 0x00, .ascq = 0x05
};

/*
 * EOM accompanies end of data only at or after early warning (SCSI-2
 * 10.2.4 and 10.2.12); with "eom-at-eod" it is set every time.
 */
static uint8_t scsi_tape_eod_bits(SCSITapeState *s)
{
    return s->eom_at_eod ? SENSE_EOM : 0;
}

static void scsi_tape_check_condition(SCSITapeReq *r, SCSISense sense)
{
    scsi_req_build_sense(&r->req, sense);
    scsi_req_complete(&r->req, CHECK_CONDITION);
}

/* Build sense data with FM/EOM/ILI bits and a valid INFORMATION field. */
static void scsi_tape_build_sense_info(SCSITapeReq *r, SCSISense sense,
                                       uint8_t bits, uint32_t information)
{
    scsi_req_build_sense(&r->req, sense);
    r->req.sense[0] |= SENSE_VALID;
    r->req.sense[2] |= bits;
    stl_be_p(&r->req.sense[SENSE_INFO_OFFSET], information);
}

static void scsi_tape_check_condition_info(SCSITapeReq *r, SCSISense sense,
                                           uint8_t bits, uint32_t information)
{
    scsi_tape_build_sense_info(r, sense, bits, information);
    scsi_req_complete(&r->req, CHECK_CONDITION);
}

/* As above, but report the status after the data phase. */
static void scsi_tape_defer_check_condition_info(SCSITapeReq *r,
                                                 SCSISense sense,
                                                 uint8_t bits,
                                                 uint32_t information)
{
    scsi_tape_build_sense_info(r, sense, bits, information);
    r->deferred_check = true;
}

/* Commands */

/* Variable-mode READ(6): one record per command. */
static int scsi_tape_read6_variable(SCSITapeReq *r, uint32_t xfer, bool sili)
{
    SCSITapeState *s = SCSI_TAPE(r->req.dev);
    SCSITapeRecKind kind;
    uint32_t len = 0;
    uint32_t n;
    bool over, under, ili = false;
    int32_t information = 0;

    /* Erase gaps are neither data blocks nor tape marks (SCSI-2 10.1.4). */
    while ((kind = scsi_tape_peek_record(s, &len)) == TAP_REC_ERASE_GAP) {
        scsi_tape_skip_gap(s);
    }

    switch (kind) {
    case TAP_REC_DATA:
        break;
    case TAP_REC_FILEMARK:
        scsi_tape_skip_filemark(s);
        scsi_tape_check_condition_info(r, scsi_tape_sense_filemark,
                                       SENSE_FILEMARK, xfer);
        return 0;
    case TAP_REC_ERASE_GAP:
        g_assert_not_reached();
    case TAP_REC_END_MEDIUM:
        scsi_tape_check_condition_info(r, scsi_tape_sense_eod,
                                       scsi_tape_eod_bits(s), xfer);
        return 0;
    case TAP_REC_IOERR:
    default:
        scsi_tape_check_condition(r, SENSE_CODE(IO_ERROR));
        return 0;
    }

    if (len > SCSI_TAPE_MAX_BLOCK_LEN) {
        scsi_tape_check_condition(r, SENSE_CODE(READ_ERROR));
        return 0;
    }

    n = MIN(len, xfer);
    if (n && blk_pread(s->qdev.conf.blk, s->pos + 4, n, r->buf, 0) < 0) {
        scsi_tape_check_condition(r, SENSE_CODE(IO_ERROR));
        return 0;
    }
    scsi_tape_skip_data(s, len);
    r->buflen = n;

    /*
     * Incorrect length: with SILI clear, a record shorter or longer than
     * requested is reported.  With SILI set, only an overlength record is,
     * and only when the block descriptor reports a non-zero block length.
     * INFORMATION is the requested length minus the record length.
     */
    over = len > xfer;
    under = len < xfer;
    if ((!sili && (over || under)) || (sili && over && s->block_size != 0)) {
        ili = true;
        information = (int32_t)xfer - (int32_t)len;
        if (n > 0) {
            scsi_tape_defer_check_condition_info(r, SENSE_CODE(NO_SENSE),
                                                 SENSE_ILI, information);
        } else {
            scsi_tape_check_condition_info(r, SENSE_CODE(NO_SENSE),
                                           SENSE_ILI, information);
        }
    }
    trace_scsi_tape_read6(s->qdev.id, r->req.lun, r->req.tag, 0, sili,
                          xfer, n, ili, information);
    return n;
}

static int scsi_tape_read6(SCSITapeReq *r, uint8_t *cdb)
{
    bool fixed = cdb[1] & 0x01;
    bool sili = cdb[1] & 0x02;
    uint32_t xfer = r->req.cmd.xfer;

    if (fixed) {
        scsi_tape_check_condition(r, SENSE_CODE(INVALID_FIELD));
        return 0;
    }
    if (xfer == 0) {
        /* Not an error; nothing is transferred and the tape does not move */
        return 0;
    }
    return scsi_tape_read6_variable(r, xfer, sili);
}

static int scsi_tape_emulate_inquiry(SCSITapeReq *r, uint8_t *outbuf)
{
    SCSITapeState *s = SCSI_TAPE(r->req.dev);
    uint8_t *cdb = r->req.cmd.buf;

    if (cdb[1] & 0x01) {
        /* EVPD: only the list of supported VPD pages is implemented. */
        if (cdb[2] != 0x00) {
            scsi_tape_check_condition(r, SENSE_CODE(INVALID_FIELD));
            return -1;
        }
        memset(outbuf, 0, 5);
        outbuf[0] = TYPE_TAPE;
        outbuf[1] = 0x00;           /* page code */
        outbuf[3] = 1;              /* page length */
        outbuf[4] = 0x00;           /* supported pages: 0x00 */
        return 5;
    }
    if (cdb[2] != 0) {
        scsi_tape_check_condition(r, SENSE_CODE(INVALID_FIELD));
        return -1;
    }

    memset(outbuf, 0, SCSI_TAPE_INQUIRY_LEN);
    outbuf[0] = TYPE_TAPE;
    outbuf[1] = 0x80;               /* RMB: removable medium */
    outbuf[2] = 0x02;               /* SCSI-2 */
    outbuf[3] = 0x02;               /* response data format */
    outbuf[4] = SCSI_TAPE_INQUIRY_LEN - 5;
    strpadcpy((char *)&outbuf[8], 8, s->vendor, ' ');
    strpadcpy((char *)&outbuf[16], 16, s->product, ' ');
    memcpy(&outbuf[32], s->ver, MIN(4, strlen(s->ver)));
    return SCSI_TAPE_INQUIRY_LEN;
}

static int scsi_tape_emulate_read_block_limits(uint8_t *outbuf)
{
    memset(outbuf, 0, 6);
    outbuf[1] = (SCSI_TAPE_MAX_BLOCK_LEN >> 16) & 0xff;
    outbuf[2] = (SCSI_TAPE_MAX_BLOCK_LEN >> 8) & 0xff;
    outbuf[3] = SCSI_TAPE_MAX_BLOCK_LEN & 0xff;
    outbuf[5] = 1;
    return 6;
}

static bool scsi_tape_xfer_refused(const SCSIRequest *req, const uint8_t *buf)
{
    switch (buf[0]) {
    case READ_6:
        return req->cmd.xfer > SCSI_TAPE_MAX_BLOCK_LEN;
    default:
        return req->cmd.xfer > SCSI_TAPE_MAX_OTHER_XFER;
    }
}

/* Commands that are answered whether or not a medium is loaded. */
static bool scsi_tape_cmd_needs_no_medium(uint8_t opcode)
{
    switch (opcode) {
    case INQUIRY:
    case REQUEST_SENSE:
        return true;
    default:
        return false;
    }
}

static int32_t scsi_tape_send_command(SCSIRequest *req, uint8_t *buf)
{
    SCSITapeReq *r = DO_UPCAST(SCSITapeReq, req, req);
    SCSITapeState *s = SCSI_TAPE(req->dev);
    uint8_t *outbuf;
    int buflen = 0;

    if (scsi_tape_xfer_refused(req, buf)) {
        scsi_tape_check_condition(r, SENSE_CODE(INVALID_FIELD));
        return 0;
    }

    if (!r->buf) {
        r->buflen = MAX(SCSI_TAPE_MIN_BUFLEN, req->cmd.xfer);
        r->buf = g_malloc0(r->buflen);
    }
    outbuf = r->buf;

    if (!s->loaded && !scsi_tape_cmd_needs_no_medium(buf[0])) {
        scsi_tape_check_condition(r, SENSE_CODE(NO_MEDIUM));
        return 0;
    }

    switch (buf[0]) {
    case TEST_UNIT_READY:
        break;

    case INQUIRY:
        buflen = scsi_tape_emulate_inquiry(r, outbuf);
        break;

    case REQUEST_SENSE:
        /* Pending sense data is returned by the SCSI bus layer. */
        buflen = scsi_build_sense_buf(outbuf, r->buflen,
                                      SENSE_CODE(NO_SENSE), true);
        break;

    case READ_BLOCK_LIMITS:
        buflen = scsi_tape_emulate_read_block_limits(outbuf);
        break;

    case READ_6:
        buflen = scsi_tape_read6(r, buf);
        break;

    default:
        scsi_tape_check_condition(r, SENSE_CODE(INVALID_OPCODE));
        break;
    }

    /* A CHECK CONDITION above has already completed the request. */
    if (req->status != -1) {
        return 0;
    }
    if (buflen <= 0) {
        scsi_req_complete(req, GOOD);
        return 0;
    }
    r->buflen = (uint32_t)buflen;
    return buflen;
}

static void scsi_tape_read_data(SCSIRequest *req)
{
    SCSITapeReq *r = DO_UPCAST(SCSITapeReq, req, req);
    uint32_t n = MIN(r->buflen, req->cmd.xfer);

    if (n) {
        /* The whole reply is handed over in one go; the next call ends it. */
        r->buflen = 0;
        scsi_req_data(req, n);
        return;
    }
    scsi_req_complete(req, r->deferred_check ? CHECK_CONDITION : GOOD);
}

static uint8_t *scsi_tape_get_buf(SCSIRequest *req)
{
    SCSITapeReq *r = DO_UPCAST(SCSITapeReq, req, req);

    return r->buf;
}

static void scsi_tape_free_request(SCSIRequest *req)
{
    SCSITapeReq *r = DO_UPCAST(SCSITapeReq, req, req);

    g_free(r->buf);
}

static const SCSIReqOps scsi_tape_reqops = {
    .size         = sizeof(SCSITapeReq),
    .free_req     = scsi_tape_free_request,
    .send_command = scsi_tape_send_command,
    .read_data    = scsi_tape_read_data,
    .get_buf      = scsi_tape_get_buf,
};

static SCSIRequest *scsi_tape_new_request(SCSIDevice *d, uint32_t tag,
                                          uint32_t lun, uint8_t *buf,
                                          void *hba_private)
{
    return scsi_req_alloc(&scsi_tape_reqops, d, tag, lun, hba_private);
}

static void scsi_tape_realize(SCSIDevice *dev, Error **errp)
{
    SCSITapeState *s = SCSI_TAPE(dev);
    bool read_only;

    if (!s->qdev.conf.blk) {
        error_setg(errp, "drive property not set");
        return;
    }

    read_only = !blk_is_inserted(s->qdev.conf.blk) ||
                !blk_supports_write_perm(s->qdev.conf.blk);
    if (!blkconf_apply_backend_options(&s->qdev.conf, read_only, false,
                                       errp)) {
        return;
    }

    if (!s->vendor) {
        s->vendor = g_strdup(SCSI_TAPE_DEFAULT_VENDOR);
    }
    if (!s->product) {
        s->product = g_strdup(SCSI_TAPE_DEFAULT_PRODUCT);
    }
    if (!s->ver) {
        s->ver = g_strdup(SCSI_TAPE_DEFAULT_VERSION);
    }

    s->qdev.type = TYPE_TAPE;
    s->qdev.blocksize = s->block_size;
    s->pos = 0;
    s->loaded = blk_is_inserted(s->qdev.conf.blk);
    if (s->loaded) {
        scsi_tape_refresh_exact_length(s);
    }
}

static const Property scsi_tape_properties[] = {
    DEFINE_PROP_DRIVE("drive", SCSITapeState, qdev.conf.blk),
    DEFINE_PROP_UINT32("block-size", SCSITapeState, block_size,
                       SCSI_TAPE_DEFAULT_BLOCK_SIZE),
    DEFINE_PROP_STRING("vendor", SCSITapeState, vendor),
    DEFINE_PROP_STRING("product", SCSITapeState, product),
    DEFINE_PROP_STRING("ver", SCSITapeState, ver),
    DEFINE_PROP_BOOL("eom-at-eod", SCSITapeState, eom_at_eod, false),
};

static void scsi_tape_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SCSIDeviceClass *sc = SCSI_DEVICE_CLASS(klass);

    sc->realize = scsi_tape_realize;
    sc->alloc_req = scsi_tape_new_request;
    dc->desc = "virtual SCSI tape drive (SIMH .tap image)";
    device_class_set_props(dc, scsi_tape_properties);
}

static const TypeInfo scsi_tape_info = {
    .name          = TYPE_SCSI_TAPE,
    .parent        = TYPE_SCSI_DEVICE,
    .instance_size = sizeof(SCSITapeState),
    .class_init    = scsi_tape_class_init,
};

static void scsi_tape_register_types(void)
{
    type_register_static(&scsi_tape_info);
}

type_init(scsi_tape_register_types)
