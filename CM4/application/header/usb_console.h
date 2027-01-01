/*
 * usb_console.h
 *
 * The USB console: the command line, and the live information page.
 */

#ifndef USB_CONSOLE_H_
#define USB_CONSOLE_H_

/* Create the two tasks of the USB console. Call console_create() first. */
void usb_uart_start(void);

#endif /* USB_CONSOLE_H_ */
