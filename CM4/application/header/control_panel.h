/*
 * control_panel.h
 *
 * Control panel in a text terminal over TCP (port CONTROL_PANEL_PORT).
 * Spec: Documents_Tools/specs/Pending/tcp_control_panel/tcp_control_panel.md
 *
 * One operator connects with telnet, PuTTY, or a raw client in key mode. The
 * task draws an 80 x 24 screen and sends only the cells that changed.
 */

#ifndef CONTROL_PANEL_H_
#define CONTROL_PANEL_H_

/* Create the panel task and register it as a control interface. Call it when
 * the network is up. */
void task_app_control_panel_create(void);

#endif /* CONTROL_PANEL_H_ */
