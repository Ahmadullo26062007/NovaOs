/* NovaOS — built-in desktop applications (kernel-side until Phase 5). */
#ifndef NOVA_APPS_H
#define NOVA_APPS_H

#include <nova/wm.h>

struct window *app_terminal_open(void);
struct window *app_sysmon_open(void);
struct window *app_about_open(void);

#endif
