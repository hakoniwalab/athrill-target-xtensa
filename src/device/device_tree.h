/*
 * The board from the Devicetree (DEVICE_CONFIG_DEVICE_TREE): the models of
 * athrill-device.
 */
#ifndef ATHRILL_XTENSA_DEVICE_TREE_H
#define ATHRILL_XTENSA_DEVICE_TREE_H

#include "device_state.h"

/* Without the key there is no board; device->failed when it cannot be made. */
void xtensa_board_build(XtensaDeviceState *device);
void xtensa_board_destroy(void);
/* The tick of a clock at which the board needs one */
void xtensa_board_tick(XtensaDeviceState *device, uint64 clock);
/* A character that was typed in the debugger. FALSE: nobody takes it. */
std_bool xtensa_board_console_input(uint8 data);

/* The devices cannot go on: ends the process, or this machine of several. */
void xtensa_device_fail(XtensaDeviceState *device);

#endif
