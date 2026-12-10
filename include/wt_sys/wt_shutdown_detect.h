#ifndef _WT_SHUTDOWN_DETECT_H
#define _WT_SHUTDOWN_DETECT_H

#ifdef CONFIG_WT_FEATURE_SHUTDOWN_DETECT
void  check_shutdown_do_reboot(void);
void  check_reboot_do_shutdown(void);
#else
static inline void check_shutdown_do_reboot(void){}
static inline void check_reboot_do_shutdown(void){}
#endif/*CONFIG_WT_FEATURE_SHUTDOWN_DETECT*/

#endif
