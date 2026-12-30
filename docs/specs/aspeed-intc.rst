===========================
ASPEED Interrupt Controller
===========================

AST2700
=======
There are a total of 480 interrupt sources in AST2700. Due to the limitation of
interrupt numbers of processors, the interrupts are merged every 32 sources for
interrupt numbers greater than 127.

There are two levels of interrupt controllers, INTC (CPU Die) and INTCIO
(I/O Die).

Interrupt Mapping
-----------------
- INTC: Handles interrupt sources 0 - 127 and integrates signals from INTCIO.
- INTCIO: Handles interrupt sources 128 - 319 independently.

Interrupt Routing
-----------------
Each interrupt goes to only one processor. The firmware selects the processor
with the route value of the interrupt:

================  ===  ===  ===
Interrupt         PSP  SSP  TSP
================  ===  ===  ===
INT0 to INT127    0    1    2
INT128 to INT319  0    2    3
================  ===  ===  ===

For example, to send an interrupt to the SSP:

- UART4 is INT8, so set its route to 1 in INTC.
- UART0 is INT263, so set its route to 2 in INTCIO.

The default route is 0, so all the interrupts go to the PSP.

Block Diagram of INT0 to INT127
-------------------------------
INT0 to INT127 do not use INTCIO. They are connected to INTC, which has their
route registers.

The interrupts go from left to right. ``-->`` is one interrupt line, and
``==>`` is the interrupts with this route. Each interrupt has its own route and
its own output pins, so there is no OR.

For example, UART4 is INT8 and uses ``int-in[8]``. If its route is 1, it goes to
``ssp-int-out[8]`` and NVIC 8 of the SSP.

.. code-block::

                      INTC (CPU die)
                      +-------------------------------------------------------------------------------------------+
                      |                +--------------------------------------+                                   |
                      |                | INT0-31 route: 0x200, 0x300, 0x400   |           +--------------------+  |
   SDMC   (INT0)   -->| int-in[0]   -->| INT0                                 |           | PSP                |  |    PSP GIC
                      | int-in[1]   -->| INT1                                 |           | psp-int-out[0]     |--|--> GIC 0
                      | int-in[2]   -->| INT2                                 | route 0   | psp-int-out[1]     |--|--> GIC 1
                      | int-in[3]   -->| INT3                                 |==========>|     ...            |  |
   HACE   (INT4)   -->| int-in[4]   -->| INT4                                 |           | psp-int-out[8]     |--|--> GIC 8
   XDMA   (INT5)   -->| int-in[5]   -->| INT5                                 |           |     ...            |  |
                      | int-in[6]   -->| INT6                                 |           | psp-int-out[127]   |--|--> GIC 127
                      | int-in[7]   -->| INT7                                 |           +--------------------+  |
   UART4  (INT8)   -->| int-in[8]   -->| INT8                                 |                                   |
                      | int-in[9]   -->| INT9                                 |           +--------------------+  |
                      | int-in[10]  -->| INT10                                |           | SSP                |  |    SSP NVIC
                      | int-in[11]  -->| INT11                                |           | ssp-int-out[0]     |--|--> NVIC 0
   SCU    (INT12)  -->| int-in[12]  -->| INT12                                | route 1   | ssp-int-out[1]     |--|--> NVIC 1
   RTC    (INT13)  -->| int-in[13]  -->| INT13                                |==========>|     ...            |  |
                      | int-in[14]  -->| INT14                                |           | ssp-int-out[8]     |--|--> NVIC 8
   EMMC   (INT15)  -->| int-in[15]  -->| INT15                                |           |     ...            |  |
                      |    ...         | ...                                  |           | ssp-int-out[127]   |--|--> NVIC 127
                      |                | INT96-127 route: 0x20C, 0x30C, 0x40C |           +--------------------+  |
                      | int-in[118] -->| INT118                               |                                   |
                      | int-in[119] -->| INT119                               |           +--------------------+  |
                      | int-in[120] -->| INT120                               |           | TSP                |  |    TSP NVIC
                      | int-in[121] -->| INT121                               |           | tsp-int-out[0]     |--|--> NVIC 0
                      | int-in[122] -->| INT122                               | route 2   | tsp-int-out[1]     |--|--> NVIC 1
                      | int-in[123] -->| INT123                               |==========>|     ...            |  |
                      | int-in[124] -->| INT124                               |           | tsp-int-out[8]     |--|--> NVIC 8
                      | int-in[125] -->| INT125                               |           |     ...            |  |
                      | int-in[126] -->| INT126                               |           | tsp-int-out[127]   |--|--> NVIC 127
                      | int-in[127] -->| INT127                               |           +--------------------+  |
                      |                +--------------------------------------+                                   |
                      +-------------------------------------------------------------------------------------------+

Block Diagram of INT256 to INT287
---------------------------------
INT256 to INT287 are connected to INTCIO first, and then to INTC. They are
group 4, so they only use ``psp-group-in[4]``, ``ssp-group-in[4]`` and
``tsp-group-in[4]`` of INTC.

The first interrupt of INTCIO is INT128, so ``in[0]`` is INT128 and ``in[128]``
is INT256.

Each interrupt has its own route, so the interrupts of one group can go to
different processors. Only the interrupts with the same route are merged by the
OR. Bit 0 is INT256 and bit 31 is INT287.

For example, if the route of UART0 is 0, and the route of UART1 and UART2 is 2,
UART0 goes to GIC 196. UART1 and UART2 are merged and go to NVIC 164 of the SSP.

.. code-block::

                      INTCIO (I/O die)                                                                                                  INTC (CPU die)
                      +-----------------------------------------------------------------------------------------------------------+     +--------------------------------------+
                      |            +---------------------------------------+                                                      |     |                                      |
                      |            | INT256-287 route: 0x090, 0x0B0, 0x0D0 |           +---------------------------------------+  |     | PSP: enable 0x1B00, status 0x1B04    |    PSP GIC
   ETH1   (INT256) -->| in[128] -->| INT256                                |           | PSP: enable 0x140, status 0x144       |  |     | psp-group-in[0] --> psp-group-out[0] |--> GIC 192
   ETH2   (INT257) -->| in[129] -->| INT257                                |           |                                       |  |     | psp-group-in[1] --> psp-group-out[1] |--> GIC 193
   ETH3   (INT258) -->| in[130] -->| INT258                                |           | bit 0  --+                            |  |     | psp-group-in[2] --> psp-group-out[2] |--> GIC 194
                      | in[131] -->| INT259                                | route 0   | bit 1  --+                            |  |     | psp-group-in[3] --> psp-group-out[3] |--> GIC 195
                      | in[132] -->| INT260                                |==========>|  ...     +--> OR --> psp-group-out[4] |--|---->| psp-group-in[4] --> psp-group-out[4] |--> GIC 196
                      | in[133] -->| INT261                                |           | bit 30 --+                            |  |     | psp-group-in[5] --> psp-group-out[5] |--> GIC 197
                      | in[134] -->| INT262                                |           | bit 31 --+                            |  |     | psp-group-in[6] --> psp-group-out[6] |--> GIC 198
   UART0  (INT263) -->| in[135] -->| INT263                                |           +---------------------------------------+  |     | psp-group-in[7] --> psp-group-out[7] |--> GIC 199
   UART1  (INT264) -->| in[136] -->| INT264                                |                                                      |     | psp-group-in[8] --> psp-group-out[8] |--> GIC 200
   UART2  (INT265) -->| in[137] -->| INT265                                |                                                      |     | psp-group-in[9] --> psp-group-out[9] |--> GIC 201
   UART3  (INT266) -->| in[138] -->| INT266                                |                                                      |     |                                      |
   UART5  (INT267) -->| in[139] -->| INT267                                |           +---------------------------------------+  |     | SSP: enable 0x2B00, status 0x2B04    |    SSP NVIC
   UART6  (INT268) -->| in[140] -->| INT268                                |           | SSP: enable 0x1C0, status 0x1C4       |  |     | ssp-group-in[0] --> ssp-group-out[0] |--> NVIC 160
   UART7  (INT269) -->| in[141] -->| INT269                                |           |                                       |  |     | ssp-group-in[1] --> ssp-group-out[1] |--> NVIC 161
   UART8  (INT270) -->| in[142] -->| INT270                                |           | bit 0  --+                            |  |     | ssp-group-in[2] --> ssp-group-out[2] |--> NVIC 162
   UART9  (INT271) -->| in[143] -->| INT271                                | route 2   | bit 1  --+                            |  |     | ssp-group-in[3] --> ssp-group-out[3] |--> NVIC 163
   UART10 (INT272) -->| in[144] -->| INT272                                |==========>|  ...     +--> OR --> ssp-group-out[4] |--|---->| ssp-group-in[4] --> ssp-group-out[4] |--> NVIC 164
   UART11 (INT273) -->| in[145] -->| INT273                                |           | bit 30 --+                            |  |     | ssp-group-in[5] --> ssp-group-out[5] |--> NVIC 165
   UART12 (INT274) -->| in[146] -->| INT274                                |           | bit 31 --+                            |  |     | ssp-group-in[6] --> ssp-group-out[6] |--> NVIC 166
                      | in[147] -->| INT275                                |           +---------------------------------------+  |     | ssp-group-in[7] --> ssp-group-out[7] |--> NVIC 167
                      | in[148] -->| INT276                                |                                                      |     | ssp-group-in[8] --> ssp-group-out[8] |--> NVIC 168
                      | in[149] -->| INT277                                |                                                      |     | ssp-group-in[9] --> ssp-group-out[9] |--> NVIC 169
                      | in[150] -->| INT278                                |                                                      |     |                                      |
                      | in[151] -->| INT279                                |           +---------------------------------------+  |     | TSP: enable 0x3B00, status 0x3B04    |    TSP NVIC
                      | in[152] -->| INT280                                |           | TSP: enable 0x240, status 0x244       |  |     | tsp-group-in[0] --> tsp-group-out[0] |--> NVIC 160
                      | in[153] -->| INT281                                |           |                                       |  |     | tsp-group-in[1] --> tsp-group-out[1] |--> NVIC 161
                      | in[154] -->| INT282                                |           | bit 0  --+                            |  |     | tsp-group-in[2] --> tsp-group-out[2] |--> NVIC 162
                      | in[155] -->| INT283                                | route 3   | bit 1  --+                            |  |     | tsp-group-in[3] --> tsp-group-out[3] |--> NVIC 163
   EHCI3  (INT284) -->| in[156] -->| INT284                                |==========>|  ...     +--> OR --> tsp-group-out[4] |--|---->| tsp-group-in[4] --> tsp-group-out[4] |--> NVIC 164
   EHCI4  (INT285) -->| in[157] -->| INT285                                |           | bit 30 --+                            |  |     | tsp-group-in[5] --> tsp-group-out[5] |--> NVIC 165
                      | in[158] -->| INT286                                |           | bit 31 --+                            |  |     | tsp-group-in[6] --> tsp-group-out[6] |--> NVIC 166
   PCIE2  (INT287) -->| in[159] -->| INT287                                |           +---------------------------------------+  |     | tsp-group-in[7] --> tsp-group-out[7] |--> NVIC 167
                      |            +---------------------------------------+                                                      |     | tsp-group-in[8] --> tsp-group-out[8] |--> NVIC 168
                      |                                                                                                           |     | tsp-group-in[9] --> tsp-group-out[9] |--> NVIC 169
                      |                                                                                                           |     |                                      |
                      +-----------------------------------------------------------------------------------------------------------+     +--------------------------------------+
