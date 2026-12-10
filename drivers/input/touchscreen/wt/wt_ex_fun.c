/*
 *
 * wt TouchScreen common function.
 *
 * Copyright (c) 2012-2019, wt Ltd. All rights reserved.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

/*****************************************************************************
*
* File Name: wt_ex_fun.c
*
* Author: wt  Driver Team
*
* Created: 2019-11-06
*****************************************************************************/

/*****************************************************************************
* 1.Included header files
*****************************************************************************/
#include <linux/proc_fs.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/seq_file.h>
#include <linux/of.h>
//for drm panel notify
#include <drm/drm_panel.h>

/*****************************************************************************
* Private constant and macro definitions using #define
*****************************************************************************/
#define PROC_NODE
//#define PROC_LIB
#define  HARDWARE_TP

#define WT_PROC_TOUCHSCREEN_FOLDER                   "touchscreen"
#define WT_PROC_GMONDE00000100_FILE                  "gmnode00000100"
#define WT_PROC_CTP_OPENSHORT_TEST_FILE            "ctp_openshort_test"

struct proc_dir_entry *wt_proc_touchscreen_dir;

struct proc_dir_entry *wt_proc_gmnode_file = NULL;
struct proc_dir_entry *wt_proc_ctp_openshort_test_file = NULL;

//for drm panel notify
struct drm_panel *active_panel;
/****************************************************************************/
/*macro definitions and function for detail IC ,  FTS_REG_FW_VER for focaltech reg*/
#define FTS_REG_FW_VER                      0xA6
#define FTS_REG_CHIP_ID                     0xA3
#define FTS_REG_CHIP_ID2                    0x9F
extern int fts_read_reg(u8 , u8 *);
/***************************************************************************/

extern int wt_fts_factory_test(void);

/*****************************************************************************
*  Function prototypes
*  0 : /proc/touchscreen/ctp_openshort_test
*  1 : /proc/gmnode00000100
*
*  check proc/touchscreen/ctp_openshort_test , if exist ,
*  cat it ,  result=1 : Success , other failed
*
*  than check  /proc/gmnode00000100, if exist,
*  load /vendor/lib64/libopenshort.so
*****************************************************************************/

/*1 :  wt_proc_ctp_openshort_test_fops part*/
static int wt_openshort_test_proc_show(struct seq_file *m, void *v)
{
    if(wt_fts_factory_test() < 0)
        seq_printf(m, "%s\n", "result=0");
    else
        seq_printf(m, "%s\n", "result=1");
    return 0;
}

static int wt_openshort_test__open(struct inode *inode, struct file *file)
{
    return single_open(file, wt_openshort_test_proc_show, NULL);
}

static const struct file_operations wt_proc_ctp_openshort_test_fops = {
.open 	= wt_openshort_test__open,
.read 		= seq_read,
.llseek	= seq_lseek,
.release	= single_release,
};


/*2 : wt_gmnode_proc_fops part*/
static int wt_gmnode_proc_show(struct seq_file *m, void *v)
{
    seq_printf(m, "%s\n", "Please load the /vendor/lib64/libopenshort.so");
    return 0;
}

static int wt_gmnode_open(struct inode *inode, struct file *file)
{
    return single_open(file, wt_gmnode_proc_show, NULL);
}

static const struct file_operations wt_gmnode_proc_fops = {
.open		= wt_gmnode_open,
.read		= seq_read,
.llseek	= seq_lseek,
.release	= single_release,
};

/*proc init part*/
static int __init wt_proc_node_init(void)
{
    wt_proc_touchscreen_dir = proc_mkdir(WT_PROC_TOUCHSCREEN_FOLDER , NULL);
    if (wt_proc_touchscreen_dir == NULL)  {
        printk(KERN_ERR "%s: wt_proc_touchpanel_dir file create failed!\n", __func__);
    }else{
#ifdef PROC_NODE
        wt_proc_ctp_openshort_test_file = proc_create(WT_PROC_CTP_OPENSHORT_TEST_FILE,
		(S_IWUSR | S_IRUGO), wt_proc_touchscreen_dir, &wt_proc_ctp_openshort_test_fops);
        if(wt_proc_ctp_openshort_test_file ==NULL){
            printk(KERN_ERR "%s: wt_proc_ctp_openshort_test_file create failed!\n", __func__);
            remove_proc_entry(WT_PROC_TOUCHSCREEN_FOLDER, NULL);
        }else{
            printk("%s:  proc_create WT_PROC_CTP_OPENSHORT_TEST_FILE success",__func__);
        }
#endif
    }

#ifdef PROC_LIB
    wt_proc_gmnode_file =proc_create(WT_PROC_GMONDE00000100_FILE, 0,  NULL, &wt_gmnode_proc_fops);
    if (wt_proc_gmnode_file == NULL) {
        printk(KERN_ERR "%s: wt_proc_gmnode_file create failed!\n", __func__);
    }else{
        printk("%s:  proc_create WT_PROC_GMONDE00000100_FILE success",__func__);
    }
#endif

    return  0;
}

fs_initcall(wt_proc_node_init);


/*****************************************************************************
* Function prototypes for wt
*****************************************************************************/
/*Just for TP hardware info*/
#ifdef HARDWARE_TP
int tid_hardware_info_get(char *buf, int size)
{
    u8 fwver = 0;
    u8 idh = 0;
    u8 idl = 0;

    // read chip id high and low part
    fts_read_reg(FTS_REG_CHIP_ID, &idh);
    fts_read_reg(FTS_REG_CHIP_ID2, &idl);
    //read fw version
    fts_read_reg(FTS_REG_FW_VER, &fwver);
    //output the total information for factory hardwareinfo
    snprintf(buf, size, "fts_ts: 0x%02x%02x, fwver: %02x \n",  idh, idl, fwver);
    return 0;
}
#endif

/*****************************************************************************
×check_default_tp for drm_panel
*****************************************************************************/
int check_default_tp(struct device_node *dt, const char *prop)
{
    const char *active_tp;
    const char *compatible;
    char *start;
    int ret;

    ret = of_property_read_string(dt->parent, prop, &active_tp);
    if (ret) {
        pr_err(" FTS_TS %s:fail to read %s %d\n", __func__, prop, ret);
        return -ENODEV;
    }

    ret = of_property_read_string(dt, "compatible", &compatible);
    if (ret < 0) {
         pr_err(" FTS_TS %s:fail to read %s %d\n", __func__, "compatible", ret);
         return -ENODEV;
    }

    start = strnstr(active_tp, compatible, strlen(active_tp));
    if (start == NULL) {
        pr_err(" FTS_TS %s:no match compatible, %s, %s\n",
		__func__, compatible, active_tp);
        ret = -ENODEV;
    }

    return ret;
}

/*****************************************************************************
*check_dt for drm_panel
*****************************************************************************/
int check_dt(struct device_node *np)
{
    int i;
    int count;
    struct device_node *node;
    struct drm_panel *panel;

    count = of_count_phandle_with_args(np, "panel", NULL);
    printk("[FTS_TS] %s count = %d\n", __func__, count);
    if (count <= 0)
        return 0;

    for (i = 0; i < count; i++) {
        node = of_parse_phandle(np, "panel", i);
        printk("[FTS_TS] %s parse_phandle node == %d\n", __func__, node == NULL ? 0 : 1);
        panel = of_drm_find_panel(node);
        of_node_put(node);
        if (!IS_ERR(panel)) {
            printk("[FTS_TS] %s panel fond\n", __func__);
            active_panel = panel;
            return 0;
        }
    }
    return -ENODEV;
}



