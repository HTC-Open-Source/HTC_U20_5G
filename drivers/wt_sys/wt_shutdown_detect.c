/*
 * WT shutdown_detect Driver
 * Copyright (c)  2019-2020 WT Corporation
 *
 */

#include <linux/sched.h>
#include <linux/init.h>
#include <linux/sched/rt.h>
#include <linux/interrupt.h>
#include <linux/mm.h>
#include <linux/fs.h>
#include <linux/mount.h>
#include <linux/kdev_t.h>
#include <linux/major.h>
#include <linux/reboot.h>
#include <linux/sysrq.h>
#include <linux/kbd_kern.h>
#include <linux/proc_fs.h>
#include <linux/nmi.h>
#include <linux/quotaops.h>
#include <linux/perf_event.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/suspend.h>
#include <linux/writeback.h>
#include <linux/swap.h>
#include <linux/spinlock.h>
#include <linux/vt_kern.h>
#include <linux/workqueue.h>
#include <linux/hrtimer.h>
#include <linux/delay.h>
#include <linux/oom.h>
#include <linux/input.h>
#include <linux/uaccess.h>
#include <linux/moduleparam.h>
#include <linux/jiffies.h>
#include <linux/syscalls.h>
#include <linux/of.h>
#include <linux/rcupdate.h>
#include <wt_sys/wt_shutdown_detect.h>


#define SEQ_printf(m, x...)     \
    do {                        \
        if (m)                  \
            seq_printf(m, x);   \
        else                    \
            pr_debug(x);        \
    } while (0)

#define TIMEOUT_90S      "timeout"
#define REBOOT_FLAG      "reboot"
#define SHUTDOWN_FLAG    "shutdown"
#define SHUTDOWN_ENABLE  "enable"
#define WTDELAY 90

/*parameters
 *@init_doreboot_enable: 0,enable shutdown_detect,set by init
 *@init_doreboot_flag: 1, normal rebootOrshutdown
 *@shutdown_flag: 1,normal shutdown
 *reboot_flag:1 normal reboot
 */
struct wt_shutdown_detect {
int init_doreboot_enable;
int init_doreboot_flag;
int shutdown_flag;
int reboot_flag;
};

struct wt_shutdown_detect wt_shutdown_detect_flag;

struct timer_list shutdown_t;
static int wt_boot_mode;

static int wt_get_boot_mode(char *str)
{
	int rc;

	rc = strncmp(str, "charger", 7);
	if(rc == 0){
		pr_err("%s: Off charger mode!\n", __func__);
		wt_boot_mode=1;
	}
	return 0;
}
__setup("androidboot.mode=",wt_get_boot_mode);

static void pet_shutdown_timeout_fn(struct timer_list *t)
{
	panic("BUG: shutdown 90s timeout");
}

void  check_shutdown_do_reboot(void)
{
	if(!wt_shutdown_detect_flag.init_doreboot_enable)
		return;

	if (!wt_shutdown_detect_flag.init_doreboot_flag) {
		/*clear init_doreboot_flag for one-shot time exception*/
		wt_shutdown_detect_flag.init_doreboot_flag = 1;
		panic("unexpect reboot or shutdown occured");
	}

        if (wt_shutdown_detect_flag.shutdown_flag) {
                /*clear shutdown_flag for one-shot time exception*/
                wt_shutdown_detect_flag.shutdown_flag = 0;
		panic("shutdown occured during reboot flow");
        }
	return;
}

void  check_reboot_do_shutdown(void)
{
	if(!wt_shutdown_detect_flag.init_doreboot_enable)
		return;

	if (!wt_shutdown_detect_flag.init_doreboot_flag) {
		/*clear init_do_reboot_flag for one-shot time exception*/
		wt_shutdown_detect_flag.init_doreboot_flag = 1;
		panic("unexpect reboot or shutdown occured");
	}
	if (wt_shutdown_detect_flag.reboot_flag) {
		/*clear shutdown_flag for one-shot time exception*/
		wt_shutdown_detect_flag.reboot_flag = 0;
                panic("reboot occured during shutdown flow");
	}
	return;
}

static void init_shutdown_detect_flag(void)
{
	wt_shutdown_detect_flag.init_doreboot_enable = 0;
	wt_shutdown_detect_flag.init_doreboot_flag = 0;
	wt_shutdown_detect_flag.shutdown_flag = 0;
	wt_shutdown_detect_flag.reboot_flag = 0;
}

static ssize_t shutdown_detect_trigger(struct file *filp, const char *ubuf, size_t cnt, loff_t *data)
{
	char buf[64];

	if (cnt >= sizeof(buf))
		return -EINVAL;

	if (copy_from_user(&buf, ubuf, cnt))
		return -EFAULT;

	buf[cnt] = '\0';

	/*skip charger mode,as charger mode call sys_reboot by design*/
	if (wt_boot_mode){
		wt_shutdown_detect_flag.init_doreboot_flag=1;
		return cnt;
	}

	pr_err("shutdown_detect: shutdown_flag is %s\n",buf);

	if (!memcmp(buf,SHUTDOWN_ENABLE,strlen(SHUTDOWN_ENABLE))) {
		wt_shutdown_detect_flag.init_doreboot_enable=1;
		return cnt;
	}

	if (!memcmp(buf,TIMEOUT_90S,strlen(TIMEOUT_90S))) {
		timer_setup(&shutdown_t, pet_shutdown_timeout_fn, 0);
		shutdown_t.expires = jiffies + WTDELAY*HZ;
		add_timer(&shutdown_t);
		return cnt;
	}

	if (!memcmp(buf,SHUTDOWN_FLAG,strlen(SHUTDOWN_FLAG))) {
		wt_shutdown_detect_flag.init_doreboot_flag=1;
		wt_shutdown_detect_flag.shutdown_flag=1;
		return cnt;
	}

	if (!memcmp(buf,REBOOT_FLAG,strlen(REBOOT_FLAG))) {
		wt_shutdown_detect_flag.init_doreboot_flag=1;
		wt_shutdown_detect_flag.reboot_flag=1;
		return cnt;
	}

	return cnt;
}

static int shutdown_detect_show(struct seq_file *m, void *v)
{
	SEQ_printf(m, "=== wt shutdown_detect controller ===\n");
	SEQ_printf(m, "=== timeout ===\n");
	SEQ_printf(m, "=== reboot ===\n");
	SEQ_printf(m, "=== shutdown ===\n");
	SEQ_printf(m, "=== enable ===\n");
	return 0;
}

static int shutdown_detect_open(struct inode *inode, struct file *file)
{
	return single_open(file, shutdown_detect_show, inode->i_private);
}

static const struct file_operations shutdown_detect_fops = {
	.open        = shutdown_detect_open,
	.write       = shutdown_detect_trigger,
	.read        = seq_read,
	.llseek      = seq_lseek,
	.release     = single_release,
};


static int __init init_shutdown_detect_ctrl(void)
{
	struct proc_dir_entry *pe;

	init_shutdown_detect_flag();
	pr_err("shutdown_detect:register shutdown_detect interface\n");
	pe = proc_create("shutdown_detect", 0777, NULL, &shutdown_detect_fops);
	if (!pe) {
		pr_err("shutdown_detect:Failed to register shutdown_detect interface\n");
		return -ENOMEM;
	}
	return 0;
}

device_initcall(init_shutdown_detect_ctrl);

