/*
 * file abov_sar_df.c
 * brief abov_df Driver for two channel SAP using
 *
 * Driver for the ABOV
 * Copyright (c) 2015-2016 ABOV Corp
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */
#define DRIVER_NAME "abov_sar_df"
#define USE_SENSORS_CLASS

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/device.h>
#include <linux/sensors.h>
#include <linux/interrupt.h>
#include <linux/regulator/consumer.h>
#include <linux/notifier.h>
#include <linux/usb.h>
#include <linux/power_supply.h>
#include <linux/hardware_info.h>
#include <linux/input/abov_sar_df.h> /* main struct, interrupt,init,pointers */

#include <asm/segment.h>
#include <asm/uaccess.h>
#include <asm/atomic.h>
#include <linux/async.h>
#include <linux/firmware.h>
#define SLEEP(x)	mdelay(x)

#define C_I2C_FIFO_SIZE 8

#define I2C_MASK_FLAG	(0x00ff)

static u8 df_checksum_h;
static u8 df_checksum_h_bin;
static u8 df_checksum_l;
static u8 df_checksum_l_bin;

#define IDLE 0
#define ACTIVE 1
#define S_PROX   1
#define S_BODY   2

//chk61068,linliwei.wt,MODIFY,20200805,研发阶段添加的DEBUG LOG在量产版本中需要去掉
#define ABOVDF_DEBUG 0
#define LOG_TAG "ABOVDF-->"

#define TEMPORARY_HOLD_TIME	500
struct wakeup_source wakesrc_df;

#if ABOVDF_DEBUG
#define LOG_INFO(fmt, args...)    pr_info(LOG_TAG fmt, ##args)
#else
#define LOG_INFO(fmt, args...)
#endif

#define LOG_DBG(fmt, args...)	pr_info(LOG_TAG fmt, ##args)
#define LOG_ERR(fmt, args...)   pr_err(LOG_TAG fmt, ##args)

static int df_fw_update_status;
static int df_mEnabled;
static int df_programming_done;
pabovXX_df_t abov_sar_df_ptr;

/**
 * struct abov_df
 * Specialized struct containing input event data, platform data, and
 * last cap state read if needed.
 */
typedef struct abov_df {
	pbuttonInformation_df_t pbuttonInformation_df;
	pabov_df_platform_data_t hw; /* specific platform data settings */
} abov_df_t, *pabov_df_t;

extern char Sar_name[HARDWARE_MAX_ITEM_LONGTH];

static void DfForcetoTouched(pabovXX_df_t this)
{
	pabov_df_t pDevice = NULL;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
	struct input_dev *input_df_ch2 = NULL;
	struct _buttonInfo_df *pCurrentButton  = NULL;

    if (!this)
        return;
	pDevice = this->pDevice;
	if (this && pDevice) {
		LOG_INFO("DfForcetoTouched()\n");

		pCurrentButton = pDevice->pbuttonInformation_df->buttons_df;
		input_df_ch0 = pDevice->pbuttonInformation_df->input_df_ch0;
		input_df_ch1 = pDevice->pbuttonInformation_df->input_df_ch1;
		input_df_ch2 = pDevice->pbuttonInformation_df->input_df_ch2;
		pCurrentButton->state = ACTIVE;
		if (df_mEnabled) {
			input_report_abs(input_df_ch0, ABS_DISTANCE, 1);
			input_sync(input_df_ch0);
			input_report_abs(input_df_ch1, ABS_DISTANCE, 1);
			input_sync(input_df_ch1);
			input_report_abs(input_df_ch2, ABS_DISTANCE, 1);
			input_sync(input_df_ch2);			
		}
		LOG_INFO("Leaving DfForcetoTouched()\n");
	}
}

/**
 * fn static int df_write_register(pabovXX_df_t this, u8 address, u8 value)
 * brief Sends a write register to the device
 * param this Pointer to main parent struct
 * param address 8-bit register address
 * param value   8-bit register value to write to address
 * return Value from i2c_master_send
 */
static int df_write_register(pabovXX_df_t this, u8 address, u8 value)
{
	struct i2c_client *i2c = 0;
	char buffer[2];
	int returnValue = 0;

	buffer[0] = address;
	buffer[1] = value;
	returnValue = -ENOMEM;
	if (this && this->bus) {
		i2c = this->bus;

		returnValue = i2c_master_send(i2c, buffer, 2);
		LOG_INFO("df_write_register Addr: 0x%02x Val: 0x%02x Return: %d\n",
				address, value, returnValue);
	}
	if (returnValue < 0) {
		DfForcetoTouched(this);
		LOG_DBG("Write_register-DfForcetoTouched()\n");
	}
	return returnValue;
}

/**
 * fn static int df_read_register(pabovXX_df_t this, u8 address, u8 *value)
 * brief Reads a register's value from the device
 * param this Pointer to main parent struct
 * param address 8-Bit address to read from
 * param value Pointer to 8-bit value to save register value to
 * return Value from i2c_smbus_read_byte_data if < 0. else 0
 */
static int df_read_register(pabovXX_df_t this, u8 address, u8 *value)
{
	struct i2c_client *i2c = 0;
	s32 returnValue = 0;

	if (this && value && this->bus) {
		i2c = this->bus;
		returnValue = i2c_smbus_read_byte_data(i2c, address);
		LOG_INFO("df_read_register Addr: 0x%02x Return: 0x%02x\n",
				address, returnValue);
		if (returnValue >= 0) {
			*value = returnValue;
			return 0;
		} else {
			return returnValue;
		}
	}
	DfForcetoTouched(this);
	LOG_INFO("df_read_register-DfForcetoTouched()\n");
	return -ENOMEM;
}


/**
 * brief Perform a manual offset calibration
 * param this Pointer to main parent struct
 * return Value return value from the write register
 */
static int df_manual_offset_calibration(pabovXX_df_t this)
{
	s32 returnValue = 0;

	returnValue = df_write_register(this, ABOV_RECALI_REG, 0x01);
	return returnValue;
}

/**
 * brief sysfs show function for manual calibration which currently just
 * returns register value.
 */
static ssize_t calibration_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u8 recali_s = 0;
	pabovXX_df_t this = dev_get_drvdata(dev);

	LOG_INFO("Check calibration status\n");
	df_read_register(this, ABOV_RECALI_CHECK_REG, &recali_s);
	return scnprintf(buf, PAGE_SIZE, "%d\n", recali_s);
}

/* brief sysfs store function for manual calibration */
static ssize_t calibration_store(struct device *dev,
		struct device_attribute *attr,
		const char *buf, size_t count)
{
	pabovXX_df_t this = dev_get_drvdata(dev);
	unsigned long val;

	if (kstrtoul(buf, 0, &val))
		return -EINVAL;
	if (val) {
		LOG_INFO("Performing df_manual_offset_calibration()\n");
		df_manual_offset_calibration(this);
	}
	return count;
}

static DEVICE_ATTR(calibration, 0644, calibration_show,calibration_store);
static struct attribute *abov_df_attributes[] = {
	&dev_attr_calibration.attr,
	NULL,
};
static struct attribute_group abov_df_attr_group = {
	.attrs = abov_df_attributes,
};

/**
 * fn static int df_read_regStat(pabovXX_df_t this)
 * brief Shortcut to read what caused interrupt.
 * details This is to keep the drivers a unified
 * function that will read whatever register(s)
 * provide information on why the interrupt was caused.
 * param this Pointer to main parent struct
 * return If successful, Value of bit(s) that cause interrupt, else 0
 */
static int df_read_regStat(pabovXX_df_t this)
{
	u8 data = 0;

	if (this) {
		if (df_read_register(this, ABOV_IRQSTAT_REG, &data) == 0)
			return (data & 0x00FF);
	}
	return 0;
}

/**
 * brief  Initialize I2C config from platform data
 * param this Pointer to main parent struct
 *
 */
static void df_hw_init(pabovXX_df_t this)
{
	pabov_df_t pDevice = 0;
	pabov_df_platform_data_t pdata = 0;
	int i = 0;
	/* configure device */
	LOG_INFO("Inside df_hw_init().\n");
    if (!this)
        return;
	pDevice = this->pDevice;
	pdata = pDevice->hw;
	if (this) {
		while (i < pdata->i2c_reg_num) {
			/* Write all registers/values contained in i2c_reg */
			df_write_register(this, pdata->pi2c_reg_df[i].reg,
					pdata->pi2c_reg_df[i].val);
			i++;
		}
	} else {
		LOG_DBG("ERROR! platform data\n");
		/* Force to touched if error */
		DfForcetoTouched(this);
		LOG_INFO("Hardware_init-DfForcetoTouched()\n");
	}
	LOG_INFO("Exiting df_hw_init().\n");
}

/**
 * fn static int df_initialize(pabovXX_df_t this)
 * brief Performs all initialization needed to configure the device
 * param this Pointer to main parent struct
 * return Last used command's return value (negative if error)
 */
static int df_initialize(pabovXX_df_t this)
{
	if (this) {
		LOG_INFO("enter df_initialize().\n");

		df_hw_init(this);
		msleep(300); /* make sure everything is running */

		LOG_INFO("Exiting df_initialize(). \n");
		df_programming_done = ACTIVE;
		return 0;
	}

	df_programming_done = IDLE;
	return -ENOMEM;
}

/**
 * brief Handle what to do when a touch occurs
 * param this Pointer to main parent struct
 */
static void dftouchProcess(pabovXX_df_t this)
{
	int counter = 0;
	u8 i = 0;
	int numberOfButtons = 0;
	pabov_df_t pDevice = NULL;
	struct _buttonInfo_df *buttons_df = NULL;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
	struct input_dev *input_df_ch2 = NULL;	
	struct _buttonInfo_df *pCurrentButton  = NULL;
	struct abov_df_platform_data *board;

    if (!this)
        return;
	pDevice = this->pDevice;
	board = this->board;
	if (this && pDevice) {
		LOG_INFO("Inside dftouchProcess().\n");
		df_read_register(this, ABOV_IRQSTAT_REG, &i);

		buttons_df = pDevice->pbuttonInformation_df->buttons_df;
		input_df_ch0 = pDevice->pbuttonInformation_df->input_df_ch0;
		input_df_ch1 = pDevice->pbuttonInformation_df->input_df_ch1;
		input_df_ch2 = pDevice->pbuttonInformation_df->input_df_ch2;
		numberOfButtons = pDevice->pbuttonInformation_df->buttonSize;

		if (unlikely((buttons_df == NULL) || (input_df_ch0 == NULL) || (input_df_ch1 == NULL) || (input_df_ch2 == NULL))) {
			LOG_DBG("ERROR!! buttons_df or input NULL!!!\n");
			return;
		}

		for (counter = 0; counter < numberOfButtons; counter++) {
			pCurrentButton = &buttons_df[counter];
			if (pCurrentButton == NULL) {
				LOG_DBG("ERR!current button index: %d NULL!\n",
						counter);
				return; /* ERRORR!!!! */
			}
			switch (pCurrentButton->state) {
			case IDLE: /* Button is being in far state! */
				if ((i & pCurrentButton->mask) == pCurrentButton->mask) {
					LOG_INFO("CH%d State=BODY.\n",
							counter);
					if (board->cap_channel_df_ch0 == counter) {
						input_report_abs(input_df_ch0, ABS_DISTANCE, 2);
						input_sync(input_df_ch0);
					} else if (board->cap_channel_df_ch1 == counter) {
						input_report_abs(input_df_ch1, ABS_DISTANCE, 2);
						input_sync(input_df_ch1);
					} else if (board->cap_channel_df_ch2 == counter) {
						input_report_abs(input_df_ch2, ABS_DISTANCE, 2);
						input_sync(input_df_ch2);
					}
					pCurrentButton->state = S_BODY;
				} else if ((i & pCurrentButton->mask) == (pCurrentButton->mask & 0x15)) {
					LOG_INFO("CH%d State=PROX.\n",
							counter);
					if (board->cap_channel_df_ch0 == counter) {
						input_report_abs(input_df_ch0, ABS_DISTANCE, 1);
						input_sync(input_df_ch0);
					} else if (board->cap_channel_df_ch1 == counter) {
						input_report_abs(input_df_ch1, ABS_DISTANCE, 1);
						input_sync(input_df_ch1);
					} else if (board->cap_channel_df_ch2 == counter) {
						input_report_abs(input_df_ch2, ABS_DISTANCE, 1);
						input_sync(input_df_ch2);
					}
					pCurrentButton->state = S_PROX;
				} else {
					LOG_INFO("CH%d still in IDLE State.\n",
							counter);
				}
				break;
			case S_PROX: /* Button is being in proximity! */
				if ((i & pCurrentButton->mask) == pCurrentButton->mask) {
					LOG_INFO("CH%d State=BODY.\n",
							counter);
					if (board->cap_channel_df_ch0 == counter) {
						input_report_abs(input_df_ch0, ABS_DISTANCE, 2);
						input_sync(input_df_ch0);
					} else if (board->cap_channel_df_ch1 == counter) {
						input_report_abs(input_df_ch1, ABS_DISTANCE, 2);
						input_sync(input_df_ch1);
					} else if (board->cap_channel_df_ch2 == counter) {
						input_report_abs(input_df_ch2, ABS_DISTANCE, 2);
						input_sync(input_df_ch2);
					}
					pCurrentButton->state = S_BODY;
				} else if ((i & pCurrentButton->mask) == (pCurrentButton->mask & 0x15)) {
					LOG_INFO("CH%d still in PROX State.\n",
							counter);
				} else{
					LOG_INFO("CH%d State=IDLE.\n",
							counter);
					if (board->cap_channel_df_ch0 == counter) {
						input_report_abs(input_df_ch0, ABS_DISTANCE, 0);
						input_sync(input_df_ch0);
					} else if (board->cap_channel_df_ch1 == counter) {
						input_report_abs(input_df_ch1, ABS_DISTANCE, 0);
						input_sync(input_df_ch1);
					} else if (board->cap_channel_df_ch2 == counter) {
						input_report_abs(input_df_ch2, ABS_DISTANCE, 0);
						input_sync(input_df_ch2);
					}
					pCurrentButton->state = IDLE;
				}
				break;
			case S_BODY: /* Button is being in 0mm! */
				if ((i & pCurrentButton->mask) == pCurrentButton->mask) {
					LOG_INFO("CH%d still in BODY State.\n",
							counter);
				} else if ((i & pCurrentButton->mask) == (pCurrentButton->mask & 0x15)) {
					LOG_INFO("CH%d State=PROX.\n",
							counter);
					if (board->cap_channel_df_ch0 == counter) {
						input_report_abs(input_df_ch0, ABS_DISTANCE, 1);
						input_sync(input_df_ch0);
					} else if (board->cap_channel_df_ch1 == counter) {
						input_report_abs(input_df_ch1, ABS_DISTANCE, 1);
						input_sync(input_df_ch1);
					} else if (board->cap_channel_df_ch2 == counter) {
						input_report_abs(input_df_ch2, ABS_DISTANCE, 1);
						input_sync(input_df_ch2);
					}
					pCurrentButton->state = S_PROX;
				} else{
					LOG_INFO("CH%d State=IDLE.\n",
							counter);
					if (board->cap_channel_df_ch0 == counter) {
						input_report_abs(input_df_ch0, ABS_DISTANCE, 0);
						input_sync(input_df_ch0);
					} else if (board->cap_channel_df_ch1 == counter) {
						input_report_abs(input_df_ch1, ABS_DISTANCE, 0);
						input_sync(input_df_ch1);
					} else if (board->cap_channel_df_ch2 == counter) {
						input_report_abs(input_df_ch2, ABS_DISTANCE, 0);
						input_sync(input_df_ch2);
					}
					pCurrentButton->state = IDLE;
				}
				break;
			default: /* Shouldn't be here, device only allowed ACTIVE or IDLE */
				break;
			};
		}
		LOG_INFO("Exiting dftouchProcess().\n");
	}
}

static int abov_df_get_nirq_state(unsigned irq_gpio)
{
	if (irq_gpio) {
		return !gpio_get_value(irq_gpio);
	} else {
		LOG_INFO("abov irq_gpio is not set.");
		return -EINVAL;
	}
}

static struct _totalButtonInformation_df smtcButtonInformation = {
	.buttons_df = psmtcButtons_df,
	.buttonSize = ARRAY_SIZE(psmtcButtons_df),
};

/**
 *fn static void abov_df_reg_setup_init(struct i2c_client *client)
 *brief read reg val form dts
 *      reg_array_len for regs needed change num
 *      data_array_val's format <reg val ...>
 */
static void abov_df_reg_setup_init(struct i2c_client *client)
{
	u32 data_array_len = 0;
	u32 *data_array;
	int ret, i, j;
	struct device_node *np = client->dev.of_node;

	ret = of_property_read_u32(np, "reg_array_len", &data_array_len);
	if (ret < 0) {
		LOG_DBG("data_array_len read error");
		return;
	}
	data_array = kmalloc(data_array_len * 2 * sizeof(u32), GFP_KERNEL);
	ret = of_property_read_u32_array(np, "reg_array_val",
			data_array,
			data_array_len*2);
	if (ret < 0) {
        kfree(data_array);
		LOG_DBG("data_array_val read error");
		return;
	}
	for (i = 0; i < ARRAY_SIZE(abov_df_i2c_reg_setup); i++) {
		for (j = 0; j < data_array_len*2; j += 2) {
			if (data_array[j] == abov_df_i2c_reg_setup[i].reg) {
				abov_df_i2c_reg_setup[i].val = data_array[j+1];
				LOG_DBG("read dtsi 0x%02x:0x%02x set reg\n",
					data_array[j], data_array[j+1]);
			}
		}
	}
	kfree(data_array);
}

static void abov_df_platform_data_of_init(struct i2c_client *client,
		pabov_df_platform_data_t pplatData)
{
	struct device_node *np = client->dev.of_node;
	u32 cap_channel_df_ch0, cap_channel_df_ch1, cap_channel_df_ch2;
	int ret;

	client->irq = of_get_named_gpio_flags(np, "abov_df,irq-gpio",
                      0, &pplatData->irq_gpio_flags);

	pplatData->irq_gpio = client->irq;
	ret = of_property_read_u32(np, "cap,use_channel_df_ch0", &cap_channel_df_ch0);
	ret = of_property_read_u32(np, "cap,use_channel_df_ch1", &cap_channel_df_ch1);
	ret = of_property_read_u32(np, "cap,use_channel_df_ch2", &cap_channel_df_ch2);	

	pplatData->cap_channel_df_ch0 = (int)cap_channel_df_ch0;
	pplatData->cap_channel_df_ch1 = (int)cap_channel_df_ch1;
	pplatData->cap_channel_df_ch2 = (int)cap_channel_df_ch2;
	LOG_INFO("cap_channel_df_ch0 = %d,cap_channel_df_ch1 = %d,cap_channel_df_ch2 = %d\n",
		cap_channel_df_ch0, cap_channel_df_ch1, cap_channel_df_ch2);

	pplatData->get_is_nirq_low = abov_df_get_nirq_state;
	pplatData->init_platform_hw = NULL;
	/*  pointer to an exit function. Here in case needed in the future */
	/*
	 *.exit_platform_hw = abov_exit_ts,
	 */
	pplatData->exit_platform_hw = NULL;
	abov_df_reg_setup_init(client);
	pplatData->pi2c_reg_df = abov_df_i2c_reg_setup;
	pplatData->i2c_reg_num = ARRAY_SIZE(abov_df_i2c_reg_setup);

	pplatData->pbuttonInformation_df = &smtcButtonInformation;

	ret = of_property_read_string(np, "label", &pplatData->fw_name);
	if (ret < 0) {
		LOG_DBG("firmware name read error!\n");
		return;
	}
	LOG_INFO("firmware name: %s\n", pplatData->fw_name);
}

static ssize_t calibrate_show(struct class *class,
		struct class_attribute *attr,
		char *buf)
{
	u8 recali_s = 0;
	pabovXX_df_t this = abov_sar_df_ptr;
	LOG_INFO("Check calibration status\n");
	df_read_register(this, ABOV_RECALI_CHECK_REG, &recali_s);
	return snprintf(buf, 8, "%d\n", recali_s);
}

static ssize_t calibrate_store(struct class *class,
		struct class_attribute *attr,
		const char *buf, size_t count)
{
	pabovXX_df_t this = abov_sar_df_ptr;
	pabov_df_t pDevice = NULL;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
	struct input_dev *input_df_ch2 = NULL;
	int ret = 0;

	if (!count || (this == NULL))
		return -EINVAL;

	pDevice = this->pDevice;
	input_df_ch0 = pDevice->pbuttonInformation_df->input_df_ch0;
	input_df_ch1 = pDevice->pbuttonInformation_df->input_df_ch1;
	input_df_ch2 = pDevice->pbuttonInformation_df->input_df_ch2;

	LOG_INFO("going to calibrate cap sensor\n");

	if (!strncmp(buf, "1", 1))
		ret = df_write_register(this, ABOV_RECALI_REG, 0x01);
	if (ret < 0)
		LOG_DBG("calibrate cap sensor failed\n");

	input_report_abs(input_df_ch0, ABS_DISTANCE, 0);
	input_sync(input_df_ch0);
	input_report_abs(input_df_ch1, ABS_DISTANCE, 0);
	input_sync(input_df_ch1);
	input_report_abs(input_df_ch2, ABS_DISTANCE, 0);
	input_sync(input_df_ch2);	
	return count;
}

static CLASS_ATTR(calibrate, 0660, calibrate_show, calibrate_store);

static ssize_t enable_show(struct class *class,
		struct class_attribute *attr,
		char *buf)
{
	return snprintf(buf, 8, "%d\n", df_mEnabled);
}

static ssize_t enable_store(struct class *class,
		struct class_attribute *attr,
		const char *buf, size_t count)
{
	pabovXX_df_t this = abov_sar_df_ptr;
	pabov_df_t pDevice = NULL;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
    struct input_dev *input_df_ch2 = NULL;

	if (!count || (this == NULL))
		return -EINVAL;

	pDevice = this->pDevice;
	input_df_ch0 = pDevice->pbuttonInformation_df->input_df_ch0;
	input_df_ch1 = pDevice->pbuttonInformation_df->input_df_ch1;
	input_df_ch2 = pDevice->pbuttonInformation_df->input_df_ch2;

	if ((!strncmp(buf, "1", 1)) && (df_mEnabled == 0)) {
		LOG_DBG("enable capsensor this->irq_disabled:%d,\n", this->irq_disabled);
		df_initialize(this);
		if(this->irq_disabled == 1){
			enable_irq(this->irq);
			this->irq_disabled = 0;
			LOG_DBG("abov enable_irq\n");
		}

		input_report_abs(input_df_ch0, ABS_DISTANCE, 0);
		input_sync(input_df_ch0);
		input_report_abs(input_df_ch1, ABS_DISTANCE, 0);
		input_sync(input_df_ch1);
		input_report_abs(input_df_ch2, ABS_DISTANCE, 0);
		input_sync(input_df_ch2);		
		df_mEnabled = 1;
	} else if ((!strncmp(buf, "0", 1)) && (df_mEnabled == 1)) {
		LOG_DBG("disable cap sensor\n");
		if(this->irq_disabled == 0){
			disable_irq(this->irq);
			this->irq_disabled = 1;
			LOG_DBG("abov disable_irq\n");
		}
		df_write_register(this, ABOV_CTRL_MODE_REG, 0x02);

		input_report_abs(input_df_ch0, ABS_DISTANCE, -1);
		input_sync(input_df_ch0);
		input_report_abs(input_df_ch1, ABS_DISTANCE, -1);
		input_sync(input_df_ch1);
		input_report_abs(input_df_ch2, ABS_DISTANCE, -1);
		input_sync(input_df_ch2);	
		df_mEnabled = 0;
	} else {
		LOG_DBG("unknown enable symbol\n");
	}

	return count;
}



static ssize_t reg_dump_show_df(struct class *class,
                struct class_attribute *attr,
                char *buf)
{
    u8 reg_value = 0;
    u8 msb_ch0, lsb_ch0 = 0;
    u16 reg_result = 0;
    pabovXX_df_t this = abov_sar_df_ptr;
    char *p = buf;

    //CH0 background cap
    df_read_register(this, 0x18, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x19, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_right_background_cap=%d;", reg_result);

    //CH0 refer channel cap
    df_read_register(this, 0x1a, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x1b, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_left_background_cap=%d;", reg_result);

    //CH2 background cap
    df_read_register(this, 0x1c, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x1d, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_down_background_cap=%d;", reg_result);

    //REF0 refer channel cap
    df_read_register(this, 0x1e, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x1f, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_refer0_channel_cap=%d;", reg_result);

    //CH1 refer channel cap
    df_read_register(this, 0x20, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x21, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_refer1_channel_cap=%d;", reg_result);

    //CH2 background cap
    df_read_register(this, 0x34, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x35, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_right_diff=%d;", reg_result);

    //CH1 diff
    df_read_register(this, 0x36, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x37, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_left_diff=%d;", reg_result);

    //CH2 diff
    df_read_register(this, 0x38, &reg_value);
    msb_ch0 = reg_value;
    df_read_register(this, 0x39, &reg_value);
    lsb_ch0 = reg_value;
    reg_result = (msb_ch0 << 8) | lsb_ch0;
    p += snprintf(p, PAGE_SIZE, "top_down_diff=%d", reg_result);

    return (p-buf);
}

static ssize_t reg_dump_store_df(struct class *class,
        struct class_attribute *attr,
        const char *buf, size_t count)
{
    return count;
}

static CLASS_ATTR(reg_df, 0660, reg_dump_show_df, reg_dump_store_df);



#ifdef USE_SENSORS_CLASS
static int capsensor_set_enable(struct sensors_classdev *sensors_cdev, unsigned int enable)
{
	pabovXX_df_t this = abov_sar_df_ptr;
	pabov_df_t pDevice = NULL;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
	struct input_dev *input_df_ch2 = NULL;

	pDevice = this->pDevice;
	input_df_ch0 = pDevice->pbuttonInformation_df->input_df_ch0;
	input_df_ch1 = pDevice->pbuttonInformation_df->input_df_ch1;
	input_df_ch2 = pDevice->pbuttonInformation_df->input_df_ch2;

	if ((enable == 1) && (df_mEnabled == 0)) {
		LOG_DBG("enable cap sensor\n");
		df_initialize(this);
		if(this->irq_disabled == 1){
			enable_irq(this->irq);
			this->irq_disabled = 0;
			LOG_DBG("abov enable_irq\n");
		}

		input_report_abs(input_df_ch0, ABS_DISTANCE, 0);
		input_sync(input_df_ch0);
		input_report_abs(input_df_ch1, ABS_DISTANCE, 0);
		input_sync(input_df_ch1);
		input_report_abs(input_df_ch2, ABS_DISTANCE, 0);
		input_sync(input_df_ch2);
		df_mEnabled = 1;
	} else if ((enable == 0) && (df_mEnabled == 1)) {
		LOG_DBG("disable cap sensor\n");
		if(this->irq_disabled == 0){
			disable_irq(this->irq);
			this->irq_disabled = 1;
			LOG_DBG("abov disable_irq\n");
		}

		df_write_register(this, ABOV_CTRL_MODE_REG, 0x02);
		input_report_abs(input_df_ch0, ABS_DISTANCE, -1);
		input_sync(input_df_ch0);
		input_report_abs(input_df_ch1, ABS_DISTANCE, -1);
		input_sync(input_df_ch1);
		input_report_abs(input_df_ch2, ABS_DISTANCE, -1);
		input_sync(input_df_ch2);	
		df_mEnabled = 0;
	} else {
		LOG_DBG("unknown enable symbol\n");
	}

	return 0;
}
#endif

static CLASS_ATTR(enable, 0660, enable_show, enable_store);

static ssize_t reg_show(struct class *class,
		struct class_attribute *attr,
		char *buf)
{
	u8 reg_value = 0, i;
	pabovXX_df_t this = abov_sar_df_ptr;
	char *p = buf;

	if (this->read_flag) {
		this->read_flag = 0;
		df_read_register(this, this->read_reg, &reg_value);
		p += snprintf(p, PAGE_SIZE, "(0x%02x)=0x%02x\n", this->read_reg, reg_value);
		return (p-buf);
	}

	for (i = 0; i < 0x40; i++) {
		df_read_register(this, i, &reg_value);
		p += snprintf(p, PAGE_SIZE, "(0x%02x)=0x%02x\n",
				i, reg_value);
	}

	for (i = 0x80; i < 0x8C; i++) {
		df_read_register(this, i, &reg_value);
		p += snprintf(p, PAGE_SIZE, "(0x%02x)=0x%02x\n",
				i, reg_value);
	}

	return (p-buf);
}

static ssize_t reg_store(struct class *class,
		struct class_attribute *attr,
		const char *buf, size_t count)
{
	pabovXX_df_t this = abov_sar_df_ptr;
	unsigned int val, reg, opt;
	if (sscanf(buf, "%x,%x,%x", &reg, &val, &opt) == 3) {
		LOG_INFO("%s, read reg = 0x%02x\n", __func__, *(u8 *)&reg);
		this->read_reg = *((u8 *)&reg);
		this->read_flag = 1;
	} else if (sscanf(buf, "%x,%x", &reg, &val) == 2) {
		LOG_INFO("%s,reg = 0x%02x, val = 0x%02x\n",
				__func__, *(u8 *)&reg, *(u8 *)&val);
		df_write_register(this, *((u8 *)&reg), *((u8 *)&val));
	}

	return count;
}

static CLASS_ATTR(reg, 0660, reg_show, reg_store);

static ssize_t sar_id_show(struct class *class,
		struct class_attribute *attr,
		char *buf)
{
	u8 reg_value = 0;
	pabovXX_df_t this = abov_sar_df_ptr;
	char *p = buf;

	df_read_register(this, ABOV_VENDOR_ID_REG, &reg_value);
	p += snprintf(p, PAGE_SIZE, "0x%x\n", reg_value);

	return (p-buf);
}

static ssize_t sar_id_store(struct class *class,
		struct class_attribute *attr,
		const char *buf, size_t count)
{
	LOG_INFO("[%S-%d]\n", __func__, __LINE__);
	return count;
}

static CLASS_ATTR(sar_id, 0660, sar_id_show, sar_id_store);

static struct class capsense_class = {
	.name			= "capsense",
	.owner			= THIS_MODULE,
};

static void df_ps_notify_callback_work(struct work_struct *work)
{
	pabovXX_df_t this = container_of(work, abovXX_df_t, ps_notify_work);
	pabov_df_t pDevice = NULL;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
	struct input_dev *input_df_ch2 = NULL;
	int ret = 0;

	pDevice = this->pDevice;
	input_df_ch0 = pDevice->pbuttonInformation_df->input_df_ch0;
	input_df_ch1 = pDevice->pbuttonInformation_df->input_df_ch1;
	input_df_ch2 = pDevice->pbuttonInformation_df->input_df_ch2;

	LOG_INFO("Usb insert,going to force calibrate\n");
	ret = df_write_register(this, ABOV_RECALI_REG, 0x01);
	if (ret < 0)
		LOG_DBG(" Usb insert,calibrate cap sensor failed\n");

	input_report_abs(input_df_ch0, ABS_DISTANCE, 0);
	input_sync(input_df_ch0);
	input_report_abs(input_df_ch1, ABS_DISTANCE, 0);
	input_sync(input_df_ch1);
	input_report_abs(input_df_ch2, ABS_DISTANCE, 0);
	input_sync(input_df_ch2);
}

static int df_ps_get_state(struct power_supply *psy, bool *present)
{
	union power_supply_propval pval = { 0 };
	int retval;

	retval = power_supply_get_property(psy, POWER_SUPPLY_PROP_PRESENT,
			&pval);
	if (retval) {
		LOG_DBG("%s psy get property failed\n", psy->name);
		return retval;
	}
	*present = (pval.intval) ? true : false;
	LOG_INFO("%s is %s\n", psy->name,
			(*present) ? "present" : "not present");
	return 0;
}

static int df_ps_notify_callback(struct notifier_block *self,
		unsigned long event, void *p)
{
	pabovXX_df_t this = container_of(self, abovXX_df_t, ps_notif);
	struct power_supply *psy = p;
	bool present;
	int retval;

	if ((event == PSY_EVENT_PROP_ADDED || event == PSY_EVENT_PROP_CHANGED)
			&& psy && psy->get_property && psy->name &&
			!strncmp(psy->name, "usb", sizeof("usb"))) {
		LOG_INFO("ps notification: event = %lu\n", event);
		retval = df_ps_get_state(psy, &present);
		if (retval) {
			LOG_DBG("psy get property failed\n");
			return retval;
		}

		if (event == PSY_EVENT_PROP_CHANGED) {
			if (this->ps_is_present == present) {
				LOG_INFO("ps present state not change\n");
				return 0;
			}
		}
		this->ps_is_present = present;
		schedule_work(&this->ps_notify_work);
	}

	return 0;
}

/*static char *toString(u8 *buffer, int len)
{
	int i = 0;
	int h = 0;
	int l = 0;

	if (buffer == 0 || len < 1)
		_Buffer[0] = 0x00;
	else
		for (i = 0; i < len && i < 40; i++) {
			h = (buffer[i] & 0xf0) >> 4;
			l = buffer[i] & 0x0f;
			_Buffer[i * 3 + 0] = h < 10 ? '0' + h : 'A' + (h - 10);
			_Buffer[i * 3 + 1] = l < 10 ? '0' + l : 'A' + (l - 10);
			_Buffer[i * 3 + 2] = ' ';
			_Buffer[i * 3 + 3] = 0x00;
		}

	return _Buffer;
}*/

static int _i2c_adapter_block_write_df(struct i2c_client *client, u8 *data, u8 len)
{
	u8 buffer[C_I2C_FIFO_SIZE];
	u8 left = len;
	u8 offset = 0;
	u8 retry = 0;

	struct i2c_msg msg = {
		.addr = client->addr & I2C_MASK_FLAG,
		.flags = 0,
		.buf = buffer,
	};

	if (data == NULL || len < 1) {
		LOG_ERR("Invalid : data is null or len=%d\n", len);
		return -EINVAL;
	}

	while (left > 0) {
		retry = 0;
		if (left >= C_I2C_FIFO_SIZE) {
			msg.buf = &data[offset];
			msg.len = C_I2C_FIFO_SIZE;
			left -= C_I2C_FIFO_SIZE;
			offset += C_I2C_FIFO_SIZE;
		} else {
			msg.buf = &data[offset];
			msg.len = left;
			left = 0;
		}

		while (i2c_transfer(client->adapter, &msg, 1) != 1) {
			retry++;
			if (retry > 10) {
				LOG_ERR("OUT : fail - addr:%#x len:%d \n", client->addr, msg.len);
				return -EIO;
			}
		}
	}
	return 0;
}

static int abov_df_tk_check_busy(struct i2c_client *client)
{
	int ret, count = 0;
	unsigned char val = 0x00;

	do {
		ret = i2c_master_recv(client, &val, sizeof(val));
		if (val & 0x01) {
			count++;
			if (count > 1000) {
				LOG_INFO("%s: val = 0x%x\r\n", __func__, val);
				return ret;
			}
		} else {
			break;
		}
	} while (1);

	return ret;
}

static int abov_df_tk_fw_write(struct i2c_client *client, unsigned char *addrH,
						unsigned char *addrL, unsigned char *val)
{
	int length = 36, ret = 0;
	unsigned char buf[37] = {0, };

	buf[0] = 0xAC;
	buf[1] = 0x7A;
	memcpy(&buf[2], addrH, 1);
	memcpy(&buf[3], addrL, 1);
	memcpy(&buf[4], val, 32);
	ret = _i2c_adapter_block_write_df(client, buf, length);
	if (ret < 0) {
		LOG_ERR("32 bytes write fail ...\n");
		return ret;
	}

	SLEEP(3);
	abov_df_tk_check_busy(client);

	return 0;
}

static int abov_df_tk_reset_for_bootmode(struct i2c_client *client)
{
	int ret, retry_count = 10;
	unsigned char buf[3] = {0, };

	buf[0] = 0xF0;
	buf[1] = 0xAA;

	for (retry_count = 0; retry_count < 10; retry_count++) {
		 ret = i2c_master_send(client, buf, 2);
	     if (ret < 0)
			 LOG_INFO("reset to boot mode retry : %d times!\n", retry_count);
	     else 
			 break;
	}
	if (retry_count >= 10) {
		LOG_ERR("reset to boot mode fail\n");
		return -EIO;
	}
	
	LOG_INFO("reset to boot mode succ\n");
    return ret;
}

static int abov_df_tk_fw_mode_enter(struct i2c_client *client)
{
	int ret = 0;
	unsigned char buf[3] = {0, };

	buf[0] = 0xAC;
	buf[1] = 0x5B;
	ret = i2c_master_send(client, buf, 2);
	if (ret != 2) {
		LOG_ERR("Send CMD fail ... addr:%#x CMD:%#x %#x... ret:%d\n", client->addr, buf[0], buf[1], ret);
		return -EIO;
	}
	LOG_INFO("Send CMD succ ... addr:%#x CMD:%#x %#x... ret:%d\n", client->addr, buf[0], buf[1], ret);
	SLEEP(5);

	ret = i2c_master_recv(client, buf, 1);
	if ((buf[0] != 0x31) && (buf[0] != 0x38) && (buf[0] != 0x39) && (buf[0] != 0x3A) && (buf[0] != 0x3B) && (buf[0] != 0x3C)) {		
		LOG_ERR("Enter fw downloader mode fail ... device id:%#x\n", buf[0]);
		return -EIO;
	}
	LOG_INFO("Enter fw downloader mode succ ... device id:%#x\n", buf[0]);
	
	return 0;
}

static int abov_df_tk_fw_mode_exit(struct i2c_client *client)
{
	int ret = 0;
	unsigned char buf[3] = {0, };

	buf[0] = 0xAC;
	buf[1] = 0xE1;
	ret = i2c_master_send(client, buf, 2);
	if (ret != 2) {
		LOG_ERR("Send CMD fail ... addr:%#x CMD:%#x %#x ... ret:%d\n", client->addr, buf[0], buf[1], ret);
		return -EIO;
	}
	LOG_INFO("Send CMD succ ... addr:%#x CMD:%#x %#x ... ret:%d\n", client->addr, buf[0], buf[1], ret);

	return 0;
}

static int abov_df_tk_flash_erase(struct i2c_client *client)
{
	int ret = 0;
	unsigned char buf[3] = {0, };

	buf[0] = 0xAC;
	buf[1] = 0x2E;

	ret = i2c_master_send(client, buf, 2);
	if (ret != 2) {
		LOG_ERR("Send CMD fail ... addr:%#x CMD:%#x %#x ... ret:%d\n", client->addr, buf[0], buf[1], ret);
		return -EIO;
	}
	LOG_INFO("Send CMD succ ... addr:%#x CMD:%#x %#x ... ret:%d\n", client->addr, buf[0], buf[1], ret);

	return 0;
}

static int abov_df_tk_i2c_read_checksum(struct i2c_client *client)
{
	unsigned char checksum[6] = {0, };
	unsigned char buf[7] = {0, };
	int ret;

	df_checksum_h = 0;
	df_checksum_l = 0;

	buf[0] = 0xAC;
	buf[1] = 0x9E;
	buf[2] = 0x00;
	buf[3] = 0x00;
	buf[4] = df_checksum_h_bin;
	buf[5] = df_checksum_l_bin;
	ret = i2c_master_send(client, buf, 6);

	if (ret != 6) {
		LOG_ERR("Send CMD fail ... addr:%#x CMD:%#x %#x %#x %#x %#x %#x ... ret:%d\n",
			client->addr, buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], ret);
		return -EIO;
	}
	LOG_INFO("Send CMD succ ... addr:%#x CMD:%#x %#x %#x %#x %#x %#x ... ret:%d\n",
		client->addr, buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], ret);
	
	SLEEP(5);

	buf[0] = 0x00;
	ret = i2c_master_send(client, buf, 1);
	if (ret != 1) {
		LOG_ERR("Send CMD fail ... addr:%#x CMD:%#x ... ret:%d\n", client->addr, buf[0], ret);
		return -EIO;
	}
	LOG_INFO("Send CMD succ ... addr:%#x CMD:%#x ... ret:%d\n", client->addr, buf[0], ret);
	
	SLEEP(5);

	ret = i2c_master_recv(client, checksum, 6);
	if (ret < 0) {
		LOG_ERR("Read checksum fail ... addr:%#x checksum:%#x %#x %#x %#x %#x %#x ... ret:%d\n",
			client->addr, checksum[0], checksum[1], checksum[2], checksum[3], checksum[4], checksum[5], ret);
		return -EIO;
	}
	LOG_INFO("Read checksum succ ... addr:%#x checksum:%#x %#x %#x %#x %#x %#x ... ret:%d\n",
		client->addr, checksum[0], checksum[1], checksum[2], checksum[3], checksum[4], checksum[5], ret);

	df_checksum_h = checksum[4];
	df_checksum_l = checksum[5];

	return 0;
}

static int _abov_df_fw_update(struct i2c_client *client, const u8 *image, u32 size)
{
	int ret, ii = 0;
	int count;
	unsigned short address;
	unsigned char addrH, addrL;
	unsigned char data[32] = {0, };

	LOG_INFO("%s: call in\r\n", __func__);

	if (abov_df_tk_reset_for_bootmode(client) < 0) {
		LOG_ERR("don't reset(enter boot mode)!");
		return -EIO;
	}

	SLEEP(45);

	for (ii = 0; ii < 10; ii++) {
		if (abov_df_tk_fw_mode_enter(client) < 0) {
			LOG_ERR("don't enter the download mode! %d", ii);
			SLEEP(5);
			continue;
		}
		break;
	}

	if (10 <= ii) {
		return -EAGAIN;
	}

	if (abov_df_tk_flash_erase(client) < 0) {
		LOG_ERR("don't erase flash data!");
		return -EIO;
	}

	SLEEP(1400);

	address = 0x800;
	count = size / 32;

	for (ii = 0; ii < count; ii++) {
		/* first 32byte is header */
		addrH = (unsigned char)((address >> 8) & 0xFF);
		addrL = (unsigned char)(address & 0xFF);
		memcpy(data, &image[ii * 32], 32);
		ret = abov_df_tk_fw_write(client, &addrH, &addrL, data);
		if (ret < 0) {
			LOG_INFO("fw write fail ... fail at %d(32 bytes)\n", ii);
			return ret;
		}
		
		address += 0x20;
		memset(data, 0, 32);
	}

	ret = abov_df_tk_i2c_read_checksum(client);
	ret = abov_df_tk_fw_mode_exit(client);
	if ((df_checksum_h == df_checksum_h_bin) && (df_checksum_l == df_checksum_l_bin)) {
		LOG_INFO("fw update succ ... df_checksum_h(%#x)=df_checksum_h_bin(%#x) && df_checksum_l(%#x)=df_checksum_l_bin(%#x)\n",
			df_checksum_h, df_checksum_h_bin, df_checksum_l, df_checksum_l_bin);
	} else {
		LOG_INFO("fw update fail ... df_checksum_h(%#x)!=df_checksum_h_bin(%#x) && df_checksum_l(%#x)!=df_checksum_l_bin(%#x)\n",
			df_checksum_h, df_checksum_h_bin, df_checksum_l, df_checksum_l_bin);
		ret = -1;
	}
	SLEEP(100);

	return ret;
}

static int abov_df_fw_update(bool force)
{
	int update_loop;
	pabovXX_df_t this = abov_sar_df_ptr;
	struct i2c_client *client = this->bus;
	int rc = 0;
	bool fw_upgrade = false;
	u8 fw_version = 0, fw_file_version = 0;
	u8 fw_modelno = 0, fw_file_modeno = 0;
	const struct firmware *fw = NULL;
	char fw_name[32] = {0};

	strlcpy(fw_name, this->board->fw_name, NAME_MAX);
	strlcat(fw_name, ".BIN", NAME_MAX);
	rc = request_firmware(&fw, fw_name, this->pdev);
	if (rc < 0) {
		LOG_INFO("Request firmware failed - %s (%d)\n",
				this->board->fw_name, rc);
		df_fw_update_status = 0;
		return rc;
	}

	if (force == false) {
		df_read_register(this, ABOV_VERSION_REG, &fw_version);
		df_read_register(this, ABOV_MODELNO_REG, &fw_modelno);
	}

	fw_file_modeno = fw->data[1];
	fw_file_version = fw->data[5];
	df_checksum_h_bin = fw->data[8];
	df_checksum_l_bin = fw->data[9];
    LOG_INFO("fw info:version inside ic=%#x,modelno inside ic=%#x,version inside file=%#x,modelno inside file=%#x\n",
		fw_version, fw_modelno, fw_file_version, fw_file_modeno);


	memset(Sar_name, 0x00, HARDWARE_MAX_ITEM_LONGTH);
	snprintf(Sar_name, HARDWARE_MAX_ITEM_LONGTH, "A96T346DF_Ver%#x", fw_version);

	
	if ((force) || (fw_version < fw_file_version) || (fw_modelno != fw_file_modeno)) {
		df_fw_update_status = 0;
		fw_upgrade = true;
	} else {
		LOG_INFO("Exiting fw upgrade...\n");
		df_fw_update_status = 0;
		fw_upgrade = false;
		goto rel_fw;
	}

	if (fw_upgrade) {
		for (update_loop = 0; update_loop < 10; update_loop++) {
			rc = _abov_df_fw_update(client, &fw->data[32], fw->size-32);
			if (rc < 0)
				LOG_INFO("retry : %d times!\n", update_loop);
			else {
				df_fw_update_status = 1;
				break;
			}
		}
		
		if (update_loop >= 10) {
			LOG_ERR("fw update fail,update_loop=%d\n", update_loop);
			df_fw_update_status = 0;
			rc = -EIO;
		}		
	}
	
rel_fw:
	release_firmware(fw);
	return rc;
}

static ssize_t update_fw_show(struct class *class,
		struct class_attribute *attr,
		char *buf)
{
	u8 fw_version = 0;
	pabovXX_df_t this = abov_sar_df_ptr;

	df_read_register(this, ABOV_VERSION_REG, &fw_version);

	return snprintf(buf, 16, "ABOV:0x%x\n", fw_version);
}

static ssize_t update_fw_store(struct class *class,
		struct class_attribute *attr,
		const char *buf, size_t count)
{
	pabovXX_df_t this = abov_sar_df_ptr;
	unsigned long val;
	bool irq_status_keeper = 0;
	int rc;

	if (count > 2)
		return -EINVAL;

	rc = kstrtoul(buf, 10, &val);
	if (rc != 0)
		return rc;

	if(this->irq_disabled == 0){
		irq_status_keeper = 1;
		this->irq_disabled = 1;
		disable_irq(this->irq);
	}

	mutex_lock(&this->mutex);
	if (!this->loading_fw  && val) {
		this->loading_fw = true;
		abov_df_fw_update(false);
		this->loading_fw = false;
	}
	mutex_unlock(&this->mutex);

	if(irq_status_keeper == 1){
		enable_irq(this->irq);
		this->irq_disabled = 0;
	}

	return count;
}
static CLASS_ATTR(update_fw, 0660, update_fw_show, update_fw_store);

static ssize_t force_update_fw_show(struct class *class,
		struct class_attribute *attr,
		char *buf)
{
	u8 fw_version = 0;
	pabovXX_df_t this = abov_sar_df_ptr;

	df_read_register(this, ABOV_VERSION_REG, &fw_version);

	return snprintf(buf, 16, "ABOV:0x%x\n", fw_version);
}

static ssize_t force_update_fw_store(struct class *class,
		struct class_attribute *attr,
		const char *buf, size_t count)
{
	pabovXX_df_t this = abov_sar_df_ptr;
	unsigned long val;
	bool irq_status_keeper = 0;
	int rc;

	if (count > 2)
		return -EINVAL;

	rc = kstrtoul(buf, 10, &val);
	if (rc != 0)
		return rc;

	if(this->irq_disabled == 0){
		irq_status_keeper = 1;
		this->irq_disabled = 1;
		disable_irq(this->irq);
	}

	mutex_lock(&this->mutex);
	if (!this->loading_fw  && val) {
		this->loading_fw = true;
		abov_df_fw_update(true);
		this->loading_fw = false;
	}
	mutex_unlock(&this->mutex);

	if(irq_status_keeper == 1){
		enable_irq(this->irq);
		this->irq_disabled = 0;
	}

	return count;
}
static CLASS_ATTR(force_update_fw, 0660, force_update_fw_show, force_update_fw_store);

static void capsensedf_update_work(struct work_struct *work)
{
	pabovXX_df_t this = container_of(work, abovXX_df_t, fw_update_work);

	LOG_INFO("%s: start update firmware\n", __func__);
	mutex_lock(&this->mutex);
	this->loading_fw = true;
	abov_df_fw_update(false);
	this->loading_fw = false;
	mutex_unlock(&this->mutex);	
	if (df_fw_update_status == 1)
		df_hw_init(this);
	LOG_INFO("%s: update firmware end\n", __func__);
}

static void capsensedf_fore_update_work(struct work_struct *work)
{
	pabovXX_df_t this = container_of(work, abovXX_df_t, fw_update_work);

	LOG_INFO("%s: start force update firmware\n", __func__);
	mutex_lock(&this->mutex);
	this->loading_fw = true;
	abov_df_fw_update(true);
	this->loading_fw = false;
	mutex_unlock(&this->mutex);
	LOG_INFO("%s: force update firmware end\n", __func__);
}

/**
 * detect if abov exist or not
 * return 0 if fw exist 
 * return 1 if bootloader exist
 * return 2 if chip no exist
 */
static int abov_df_detect(struct i2c_client *client)
{
	s32 returnValue = 0, i;
	u8 address = ABOV_VENDOR_ID_REG;
	u8 value = 0xAB;

	if (client) {
		for (i = 0; i < 10; i++) {
			returnValue = i2c_smbus_read_byte_data(client, address);
			if (value == returnValue) {
				LOG_INFO("abov detect success!\n");
				return NORMAL_MODE;
			}
			SLEEP(20);
		}
		for (i = 0; i < 3; i++) {
			if (abov_df_tk_fw_mode_enter(client) == 0) {
				LOG_INFO("abov boot detect success!\n");
				return BOOTLOADER_MODE;
			}
		}
	}
	LOG_INFO("abov detect failed!!!\n");
	return UNKONOW_MODE;
}


/**
 * fn static int abovdf_probe(struct i2c_client *client, const struct i2c_device_id *id)
 * brief Probe function
 * param client pointer to i2c_client
 * param id pointer to i2c_device_id
 * return Whether probe was successful
 */
static int abovdf_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	pabovXX_df_t this = 0;
	pabov_df_t pDevice = 0;
	pabov_df_platform_data_t pplatData = 0;
	bool isForceUpdate = false;
	int ret=0;
	int err =0;
	struct input_dev *input_df_ch0 = NULL;
	struct input_dev *input_df_ch1 = NULL;
	struct input_dev *input_df_ch2 = NULL;
	struct power_supply *psy = NULL;

	LOG_INFO("Inside abovdf_probe()\n");

	pplatData = kzalloc(sizeof(abov_df_platform_data_t), GFP_KERNEL);
	if (!pplatData) {
		LOG_DBG("platform data is required!\n");
		return -EINVAL;
	}
	pplatData->cap_vdd = regulator_get(&client->dev, "cap_vdd");
	if (IS_ERR(pplatData->cap_vdd)) {
		if (PTR_ERR(pplatData->cap_vdd) == -EPROBE_DEFER) {
			ret = PTR_ERR(pplatData->cap_vdd);
			goto err_vdd_defer;
		}
		LOG_INFO("%s: Failed to get regulator\n", __func__);
	} else {
		ret = regulator_enable(pplatData->cap_vdd);
		if (ret) {
			regulator_put(pplatData->cap_vdd);
			LOG_DBG("%s: Error %d enable regulator\n",
					__func__, ret);
			goto err_vdd_defer;
		}
		pplatData->cap_vdd_en = true;
		LOG_INFO("cap_vdd regulator is %s\n",
				regulator_is_enabled(pplatData->cap_vdd) ?
				"on" : "off");
	}

	/* detect if abov_df exist or not */
	ret = abov_df_detect(client);
	if (ret == UNKONOW_MODE) {
		ret = -ENODEV;
		goto err_detect_device;
	} else if (ret == BOOTLOADER_MODE) {
		LOG_INFO("abov enter boot mode\n");
		isForceUpdate = true;
	}
	abov_df_platform_data_of_init(client, pplatData);
	client->dev.platform_data = pplatData;

	if (!i2c_check_functionality(client->adapter,
				I2C_FUNC_SMBUS_READ_WORD_DATA)) {
		ret = -EIO;
		goto err_detect_device;
	}

	this = kzalloc(sizeof(abovXX_df_t), GFP_KERNEL);
	if (!this) {
		LOG_DBG("failed to alloc for main struct\n");
		ret = -EINVAL;
		goto err_platform_init;
	}

	LOG_INFO("\t Initialized Main Memory: 0x%p\n", this);

	this->sar_df_pinctl = devm_pinctrl_get(&client->dev);
	if (IS_ERR_OR_NULL(this->sar_df_pinctl)) {
		ret = PTR_ERR(this->sar_df_pinctl);
		printk("abov Target does not use pinctrl %d\n", ret);
	}

	this->pinctrl_state_default
		= pinctrl_lookup_state(this->sar_df_pinctl, "abovdf_int_default");
	if (IS_ERR_OR_NULL(this->pinctrl_state_default)) {
		ret = PTR_ERR(this->pinctrl_state_default);
		printk("abov Can not lookup %s pinstate %d\n","abovdf_int_default", ret);
	}
	wakeup_source_init(&wakesrc_df, "abov_df");

	if (this) {
		/* In case we need to redf_initialize data
		 * (e.q. if suspend reset device) */
		this->init = df_initialize;
		/* shortcut to read status of interrupt */
		this->refreshStatus = df_read_regStat;
		/* pointer to function from platform data to get pendown
		 * (1->NIRQ=0, 0->NIRQ=1) */
		this->get_nirq_low = pplatData->get_is_nirq_low;
		/* save irq in case we need to reference it */
		this->irq = gpio_to_irq(client->irq);
		/* do we need to create an irq timer after interrupt ? */
		this->useIrqTimer = 0;
		this->board = pplatData;
		/* Setup function to call on corresponding reg irq source bit */
		if (MAX_NUM_STATUS_BITS >= 8) {
			this->statusFunc[0] = 0; /* TXEN_STAT */
			this->statusFunc[1] = 0; /* UNUSED */
			this->statusFunc[2] = 0; /* UNUSED */
			this->statusFunc[3] = 0;/*read_rawData;  CONV_STAT */
			this->statusFunc[4] = 0; /* COMP_STAT */
			this->statusFunc[5] = dftouchProcess; /* RELEASE_STAT */
			this->statusFunc[6] = dftouchProcess; /* TOUCH_STAT  */
			this->statusFunc[7] = 0; /* RESET_STAT */
		}

		/* setup i2c communication */
		this->bus = client;
		i2c_set_clientdata(client, this);

		/* record device struct */
		this->pdev = &client->dev;

		/* create memory for device specific struct */
		this->pDevice = pDevice = kzalloc(sizeof(abov_df_t), GFP_KERNEL);
		LOG_INFO("\t Initialized Device Specific Memory: 0x%p\n",
				pDevice);
		abov_sar_df_ptr = this;
		if (pDevice) {
			/* for accessing items in user data (e.g. calibrate) */
			ret = sysfs_create_group(&client->dev.kobj, &abov_df_attr_group);


			/* Check if we hava a platform initialization function to call*/
			if (pplatData->init_platform_hw)
				pplatData->init_platform_hw();

			/* Add Pointer to main platform data struct */
			pDevice->hw = pplatData;

			/* Initialize the button information df_initialized with keycodes */
			pDevice->pbuttonInformation_df = pplatData->pbuttonInformation_df;

			/* Create the input device */
			input_df_ch0 = input_allocate_device();
			if (!input_df_ch0) {
				ret = -ENOMEM;
				goto err_ch0_alloc;
			}

			/* Set all the keycodes */
			__set_bit(EV_ABS, input_df_ch0->evbit);
			input_set_abs_params(input_df_ch0, ABS_DISTANCE, -1, 100, 0, 0);
			/* save the input pointer and finish initialization */
			pDevice->pbuttonInformation_df->input_df_ch0 = input_df_ch0;
			input_df_ch0->name = "ABOV Cap Touch top_right";
			if (input_register_device(input_df_ch0)) {
				LOG_INFO("add ch0 cap touch unsuccess\n");
				ret = -ENOMEM;
				goto err_ch0_register;
			}
			/* Create the input device */
			input_df_ch1 = input_allocate_device();
			if (!input_df_ch1) {
				ret = -ENOMEM;
				goto err_ch1_alloc;
			}
			/* Set all the keycodes */
			__set_bit(EV_ABS, input_df_ch1->evbit);
			input_set_abs_params(input_df_ch1, ABS_DISTANCE, -1, 100, 0, 0);
			/* save the input pointer and finish initialization */
			pDevice->pbuttonInformation_df->input_df_ch1 = input_df_ch1;
			/* save the input pointer and finish initialization */
			input_df_ch1->name = "ABOV Cap Touch top_left";
			if (input_register_device(input_df_ch1)) {
				LOG_INFO("add ch1 cap touch unsuccess\n");
				ret = -ENOMEM;
				goto err_ch1_register;
			}
			input_df_ch2 = input_allocate_device();
			if (!input_df_ch2) {
				ret = -ENOMEM;
				goto err_ch2_alloc;
			}
			__set_bit(EV_ABS, input_df_ch2->evbit);
			input_set_abs_params(input_df_ch2, ABS_DISTANCE, -1, 100, 0, 0);
			pDevice->pbuttonInformation_df->input_df_ch2 = input_df_ch2;
			input_df_ch2->name = "ABOV Cap Touch top_down";
			if (input_register_device(input_df_ch2)) {
				LOG_INFO("add ch2 cap touch unsuccess\n");
				ret = -ENOMEM;
				goto err_ch2_register;
			}			
		} else {
			ret = -ENOMEM;
			goto err_pDevice;
		}

		ret = class_register(&capsense_class);
		if (ret < 0) {
			LOG_DBG("Create fsys class failed (%d)\n", ret);
			goto err_class_register;
		}

		ret = class_create_file(&capsense_class, &class_attr_calibrate);
		if (ret < 0) {
			LOG_DBG("Create reset file failed (%d)\n", ret);
			goto err_class_creat;
		}

		ret = class_create_file(&capsense_class, &class_attr_enable);
		if (ret < 0) {
			LOG_DBG("Create enable file failed (%d)\n", ret);
			goto err_class_creat;
		}

		ret = class_create_file(&capsense_class, &class_attr_reg);
		if (ret < 0) {
			LOG_DBG("Create reg file failed (%d)\n", ret);
			goto err_class_creat;
		}

		ret = class_create_file(&capsense_class, &class_attr_sar_id);
		if (ret < 0) {
			LOG_DBG("Create sar_id file failed (%d)\n", ret);
			goto err_class_creat;
		}

		ret = class_create_file(&capsense_class, &class_attr_update_fw);
		if (ret < 0) {
			LOG_DBG("Create update_fw file failed (%d)\n", ret);
			goto err_class_creat;
		}

		ret = class_create_file(&capsense_class, &class_attr_force_update_fw);
		if (ret < 0) {
			LOG_DBG("Create update_fw file failed (%d)\n", ret);
			goto err_class_creat;
		}


        ret = class_create_file(&capsense_class, &class_attr_reg_df);
        if (ret < 0) {
            LOG_DBG("Create reg file failed (%d)\n", ret);
            return ret;
        }


#ifdef USE_SENSORS_CLASS
		sensors_capsensor_top_right_cdev.sensors_enable = capsensor_set_enable;
		sensors_capsensor_top_right_cdev.sensors_poll_delay = NULL;
		ret = sensors_classdev_register(&input_df_ch0->dev, &sensors_capsensor_top_right_cdev);
		if (ret < 0)
			LOG_DBG("create ch0 cap sensor_class  file failed (%d)\n", ret);
		sensors_capsensor_top_left_cdev.sensors_enable = capsensor_set_enable;
		sensors_capsensor_top_left_cdev.sensors_poll_delay = NULL;
		ret = sensors_classdev_register(&input_df_ch1->dev, &sensors_capsensor_top_left_cdev);
		if (ret < 0)
			LOG_DBG("create ch1 cap sensor_class file failed (%d)\n", ret);
		sensors_capsensor_top_down_cdev.sensors_enable = capsensor_set_enable;
		sensors_capsensor_top_down_cdev.sensors_poll_delay = NULL;
		ret = sensors_classdev_register(&input_df_ch2->dev, &sensors_capsensor_top_down_cdev);
		if (ret < 0)
			LOG_DBG("create ch2 cap sensor_class file failed (%d)\n", ret);
#endif
		if (this->sar_df_pinctl ) {
			err = pinctrl_select_state(this->sar_df_pinctl,
				this->pinctrl_state_default);
			if (err)
				pr_err("%s:%d cannot set pin to default state",
					__func__, __LINE__);
		}

		abovXX_df_sar_df_init(this);

		df_write_register(this, ABOV_CTRL_MODE_REG, 0x02);
		df_mEnabled = 0;

		INIT_WORK(&this->ps_notify_work, df_ps_notify_callback_work);
		this->ps_notif.notifier_call = df_ps_notify_callback;
		ret = power_supply_reg_notifier(&this->ps_notif);
		if (ret) {
			LOG_DBG(
				"Unable to register ps_notifier: %d\n", ret);
			goto free_ps_notifier;
		}

		psy = power_supply_get_by_name("usb");
		if (psy) {
			ret = df_ps_get_state(psy, &this->ps_is_present);
			if (ret) {
				LOG_DBG(
					"psy get property failed rc=%d\n",
					ret);
				goto free_ps_notifier;
			}
		}

		this->loading_fw = false;
		if (isForceUpdate == true) {
		    INIT_WORK(&this->fw_update_work, capsensedf_fore_update_work);
		} else {
			INIT_WORK(&this->fw_update_work, capsensedf_update_work);
		}
		schedule_work(&this->fw_update_work);

        LOG_INFO("Exiting abovdf_probe()\n");
		return  0;
	}
	ret =  -ENOMEM;
	goto err_this_device;

err_this_device:
free_ps_notifier:
	power_supply_unreg_notifier(&this->ps_notif);

	LOG_INFO("%s input free device.\n", __func__);
	input_free_device(input_df_ch0);
	input_free_device(input_df_ch1);
	input_free_device(input_df_ch2);
err_class_creat:
	LOG_DBG("%s unregister capsense class.\n", __func__);
	class_unregister(&capsense_class);

err_class_register:
	LOG_DBG("%s unregister ch2 device.\n", __func__);
	input_unregister_device(input_df_ch2);
err_ch2_register:
	LOG_DBG("%s input free ch2 device.\n", __func__);
	input_free_device(input_df_ch2);
err_ch2_alloc:
	LOG_DBG("%s unregister ch1 device.\n", __func__);
	input_unregister_device(input_df_ch1);
	
err_ch1_register:
	LOG_DBG("%s input free ch1 device.\n", __func__);
	input_free_device(input_df_ch1);

err_ch1_alloc:
	LOG_DBG("%s unregister ch0 device.\n", __func__);
	input_unregister_device(input_df_ch0);

err_ch0_register:
	LOG_DBG("%s input free ch0 device.\n", __func__);
	input_free_device(input_df_ch0);

err_ch0_alloc:
	LOG_DBG("%s input free pDevice.\n", __func__);
	kfree(this->pDevice);

err_pDevice:
	LOG_DBG("%s free device this.\n", __func__);
	kfree(this);

err_detect_device:
err_platform_init:
	LOG_DBG("%s svdd defer.\n", __func__);
	regulator_disable(pplatData->cap_vdd);
	regulator_put(pplatData->cap_vdd);
err_vdd_defer:
	LOG_DBG("%s free pplatData.\n", __func__);
	kfree(pplatData);

	return ret;
}

/**
 * fn static int abovdf_remove(struct i2c_client *client)
 * brief Called when device is to be removed
 * param client Pointer to i2c_client struct
 * return Value from abovXX_df_sar_df_remove()
 */
static int abovdf_remove(struct i2c_client *client)
{
	pabov_df_platform_data_t pplatData = 0;
	pabov_df_t pDevice = 0;
	pabovXX_df_t this = i2c_get_clientdata(client);

    if (!this)
        return -1;
	pDevice = this->pDevice;
	if (this && pDevice) {
		input_unregister_device(pDevice->pbuttonInformation_df->input_df_ch0);
		input_unregister_device(pDevice->pbuttonInformation_df->input_df_ch1);
		input_unregister_device(pDevice->pbuttonInformation_df->input_df_ch2);

		if (this->board->cap_vdd_en) {
			regulator_disable(this->board->cap_vdd);
			regulator_put(this->board->cap_vdd);
		}
#ifdef USE_SENSORS_CLASS
		sensors_classdev_unregister(&sensors_capsensor_top_right_cdev);
		sensors_classdev_unregister(&sensors_capsensor_top_left_cdev);
		sensors_classdev_unregister(&sensors_capsensor_top_down_cdev);
#endif
		sysfs_remove_group(&client->dev.kobj, &abov_df_attr_group);
		pplatData = client->dev.platform_data;
		if (pplatData && pplatData->exit_platform_hw)
			pplatData->exit_platform_hw();
		kfree(this->pDevice);
	}
	return abovXX_df_sar_df_remove(this);
}

/***** Kernel Suspend *****/
static int abovdf_suspend(struct device *dev)
{
  struct i2c_client *client = to_i2c_client(dev);
  pabovXX_df_t this = i2c_get_clientdata(client);

  LOG_INFO("%s start.\n", __func__);

  if(this->irq_disabled == 0){
      enable_irq_wake(this->irq);
      df_write_register(this, ABOV_CTRL_MODE_REG, 0x01);
  } else {
      df_write_register(this, ABOV_CTRL_MODE_REG, 0x02);
  }


  LOG_INFO("%s end.\n", __func__);

  return 0;
}

/***** Kernel Resume *****/
static int abovdf_resume(struct device *dev)
{
   struct i2c_client *client = to_i2c_client(dev);
   pabovXX_df_t this = i2c_get_clientdata(client);

   LOG_INFO("%s start.\n", __func__);

   if(this->irq_disabled == 0){
        disable_irq_wake(this->irq);
   }

   df_write_register(this, ABOV_CTRL_MODE_REG, 0x00);

   LOG_INFO("%s end.\n", __func__);

   return 0;
}


static SIMPLE_DEV_PM_OPS(abov_pm_ops, abovdf_suspend, abovdf_resume);


#ifdef CONFIG_OF
static const struct of_device_id abov_df_match_tbl[] = {
	{ .compatible = "abov_df," DRIVER_NAME },
	{ },
};
MODULE_DEVICE_TABLE(of, abov_df_match_tbl);
#endif

static struct i2c_device_id abov_idtable[] = {
	{ DRIVER_NAME, 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, abov_idtable);

static struct i2c_driver abovdf_driver = {
	.driver = {
		.owner  = THIS_MODULE,
		.name   = DRIVER_NAME,
		.pm = &abov_pm_ops,
	},
	.id_table = abov_idtable,
	.probe	  = abovdf_probe,
	.remove	  = abovdf_remove,
};
static int __init abovdf_init(void)
{
	return i2c_add_driver(&abovdf_driver);
}
static void __exit abovdf_exit(void)
{
	i2c_del_driver(&abovdf_driver);
}

module_init(abovdf_init);
module_exit(abovdf_exit);
#ifdef USE_THREADED_IRQ_DF
static void abovXX_df_process_interrupt(pabovXX_df_t this, u8 nirqlow)
{
	int status = 0;

	if (!this) {
		pr_err("abovXX_df_worker_func, NULL abovXX_df_t\n");
		return;
	}
	/* since we are not in an interrupt don't need to disable irq. */
	status = this->refreshStatus(this);
	LOG_INFO("Worker - Refresh Status %d\n", status);
	this->statusFunc[6](this);
	if (unlikely(this->useIrqTimer && nirqlow)) {
		/* In case we need to send a timer for example on a touchscreen
		 * checking penup, perform this here
		 */
		cancel_delayed_work(&this->dworker_df);
		schedule_delayed_work(&this->dworker_df, msecs_to_jiffies(this->irqTimeout));
		LOG_INFO("Schedule Irq timer");
	}
}


static void abovXX_df_worker_func(struct work_struct *work)
{
	pabovXX_df_t this = 0;

	if (work) {
		this = container_of(work, abovXX_df_t, dworker_df.work);
		if (!this) {
			LOG_DBG("abovXX_df_worker_func, NULL abovXX_df_t\n");
			return;
		}
		if ((!this->get_nirq_low) || (!this->get_nirq_low(this->board->irq_gpio))) {
			/* only run if nirq is high */
			abovXX_df_process_interrupt(this, 0);
		}
	} else {
		LOG_INFO("abovXX_df_worker_func, NULL work_struct\n");
	}
}
static irqreturn_t abovXX_df_interrupt_thread(int irq, void *data)
{
	pabovXX_df_t this = 0;
	this = data;

	LOG_INFO("abovXX_df_irq begin\n");

	mutex_lock(&this->mutex);
	LOG_INFO("abovXX_df_irq\n");

	if ((!this->get_nirq_low) || this->get_nirq_low(this->board->irq_gpio))
		abovXX_df_process_interrupt(this, 1);
	else
		LOG_DBG("abovXX_df_irq - nirq read high\n");
	mutex_unlock(&this->mutex);
	__pm_wakeup_event(&wakesrc_df, TEMPORARY_HOLD_TIME);
	return IRQ_HANDLED;
}
#else
static void abovXX_df_schedule_work(pabovXX_df_t this, unsigned long delay)
{
	unsigned long flags;

	if (this) {
		LOG_INFO("abovXX_df_schedule_work()\n");
		spin_lock_irqsave(&this->lock, flags);
		/* Stop any pending penup queues */
		cancel_delayed_work(&this->dworker_df);
		/*
		 *after waiting for a delay, this put the job in the kernel-global
		 workqueue. so no need to create new thread in work queue.
		 */
		schedule_delayed_work(&this->dworker_df, delay);
		spin_unlock_irqrestore(&this->lock, flags);
	} else
		LOG_DBG("abovXX_df_schedule_work, NULL pabovXX_df_t\n");
}

static irqreturn_t abovXX_df_irq(int irq, void *pvoid)
{
	pabovXX_df_t this = 0;
return IRQ_HANDLED;
	if (pvoid) {
		this = (pabovXX_df_t)pvoid;
		LOG_INFO("abovXX_df_irq\n");
		if ((!this->get_nirq_low) || this->get_nirq_low(this->board->irq_gpio)) {
			LOG_INFO("abovXX_df_irq - Schedule Work\n");
			abovXX_df_schedule_work(this, 0);
		} else
			LOG_INFO("abovXX_df_irq - nirq read high\n");
	} else
		LOG_INFO("abovXX_df_irq, NULL pvoid\n");
	return IRQ_HANDLED;
}

static void abovXX_df_worker_func(struct work_struct *work)
{
	pabovXX_df_t this = 0;
	int status = 0;
	int counter = 0;
	u8 nirqLow = 0;

	if (work) {
		this = container_of(work, abovXX_df_t, dworker_df.work);

		if (!this) {
			LOG_INFO("abovXX_df_worker_func, NULL abovXX_df_t\n");
			return;
		}
		if (unlikely(this->useIrqTimer)) {
			if ((!this->get_nirq_low) || this->get_nirq_low(this->board->irq_gpio))
				nirqLow = 1;
		}
		/* since we are not in an interrupt don't need to disable irq. */
		status = this->refreshStatus(this);
		counter = -1;
		LOG_INFO("Worker - Refresh Status %d\n", status);
		while ((++counter) < MAX_NUM_STATUS_BITS) { /* counter start from MSB */
			LOG_INFO("Looping Counter %d\n", counter);
			if (((status >> counter) & 0x01) && (this->statusFunc[counter])) {
				LOG_INFO("Function Pointer Found. Calling\n");
				this->statusFunc[counter](this);
			}
		}
		if (unlikely(this->useIrqTimer && nirqLow)) {
			/* Early models and if RATE=0 for newer models require a penup timer */
			/* Queue up the function again for checking on penup */
			abovXX_df_schedule_work(this, msecs_to_jiffies(this->irqTimeout));
		}
	} else {
		LOG_INFO("abovXX_df_worker_func, NULL work_struct\n");
	}
}
#endif

void abovXX_df_sar_df_suspend(pabovXX_df_t this)
{
	if (this) {
		//disable_irq(this->irq);
		df_write_register(this, ABOV_CTRL_MODE_REG, 0x01);
	}
}
void abovXX_df_sar_df_resume(pabovXX_df_t this)
{
	if (this) {
#ifdef USE_THREADED_IRQ_DF
		mutex_lock(&this->mutex);
		/* Just in case need to reset any uncaught interrupts */
		abovXX_df_process_interrupt(this, 0);
		mutex_unlock(&this->mutex);
#else
		abovXX_df_schedule_work(this, 0);
#endif
		if (this->init)
			this->init(this);
		//enable_irq(this->irq);
	}
}

int abovXX_df_sar_df_init(pabovXX_df_t this)
{
	int err = 0;

	if (this && this->pDevice) {
#ifdef USE_THREADED_IRQ_DF
	/* df_initialize worker function */
	INIT_DELAYED_WORK(&this->dworker_df, abovXX_df_worker_func);

	/* df_initialize mutex */
	mutex_init(&this->mutex);
	/* initailize interrupt reporting */

       this->board->irq_gpio_flags = IRQF_TRIGGER_FALLING | IRQF_ONESHOT;
       err = request_threaded_irq(this->irq, NULL, abovXX_df_interrupt_thread,
              this->board->irq_gpio_flags, this->pdev->driver->name,
              this);
	 if (err) {
		LOG_DBG("irq %d busy?\n", this->irq);
		return err;
	}
	disable_irq(this->irq);
#endif

      this->irq_disabled = 1;
#ifdef USE_THREADED_IRQ_DF
	LOG_DBG("registered with threaded irq (%d)\n", this->irq);
#endif
	/* call init function pointer (this should df_initialize all registers */
	if (this->init)
		return this->init(this);
	LOG_DBG("No init function!!!!\n");
	}
	return -ENOMEM;
}

int abovXX_df_sar_df_remove(pabovXX_df_t this)
{
	if (this) {
		cancel_delayed_work_sync(&this->dworker_df); /* Cancel the Worker Func */
		free_irq(this->irq, this);
		kfree(this);
		return 0;
	}
	return -ENOMEM;
}

MODULE_AUTHOR("ABOVDF Corp.");
MODULE_DESCRIPTION("ABOVDF Capacitive Touch Controller Driver");
MODULE_LICENSE("GPL");
MODULE_VERSION("1.1");
