// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2016-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2021-2023 Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of_gpio.h>
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/debugfs.h>
#include <linux/ratelimit.h>
#include <linux/slab.h>
#include <linux/platform_device.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <sound/tlv.h>
#include "btpower.h"
#include "btfm_slim.h"
#include "btfm_slim_slave.h"

#define DELAY_FOR_PORT_OPEN_MS (200)
#define SLIM_MANF_ID_QCOM	0x217
#define SLIM_PROD_CODE		0x221

static int btfm_num_ports_open;

/*
 * One instance, never freed. The codec component is registered from it at
 * init, whether or not SLIMbus, the ADSP or the Bluetooth chip ever come up,
 * so the sound card never waits for them. The SLIMbus device only fills in
 * slim_pgd; until then opening a Bluetooth PCM returns -ENODEV.
 */
static struct btfmslim btfm_slim_data = {
	.io_lock = __MUTEX_INITIALIZER(btfm_slim_data.io_lock),
	.xfer_lock = __MUTEX_INITIALIZER(btfm_slim_data.xfer_lock),
	.rx_chs = SLIM_SLAVE_RXPORT,
	.tx_chs = SLIM_SLAVE_TXPORT,
	.vendor_init = SLIM_SLAVE_INIT,
	.vendor_port_en = SLIM_SLAVE_PORT_EN,
};

int btfm_slim_write(struct btfmslim *btfmslim,
		uint16_t reg, uint8_t reg_val, uint8_t pgd)
{
	int ret = -1;
	uint32_t reg_addr;
	int slim_write_tries = SLIM_SLAVE_RW_MAX_TRIES;

	BTFMSLIM_DBG("Write to %s", pgd?"PGD":"IFD");
	reg_addr = SLIM_SLAVE_REG_OFFSET + reg;

	for ( ; slim_write_tries != 0; slim_write_tries--) {
		mutex_lock(&btfmslim->xfer_lock);
		ret = slim_writeb(pgd ? btfmslim->slim_pgd :
			&btfmslim->slim_ifd, reg_addr, reg_val);
		mutex_unlock(&btfmslim->xfer_lock);
		if (ret) {
			BTFMSLIM_DBG("retrying to Write 0x%02x to reg 0x%x ret %d",
					 reg_val, reg_addr, ret);
		} else {
			BTFMSLIM_DBG("Written 0x%02x to reg 0x%x ret %d", reg_val, reg_addr, ret);
			break;
		}

		usleep_range(5000, 5100);
	}
	if (ret) {
		BTFMSLIM_DBG("retrying to Write 0x%02x to reg 0x%x ret %d",
				reg_val, reg_addr, ret);
	}
	return ret;
}

int btfm_slim_read(struct btfmslim *btfmslim, uint32_t reg, uint8_t pgd)
{
	int ret = -1;
	int slim_read_tries = SLIM_SLAVE_RW_MAX_TRIES;
	uint32_t reg_addr;
	BTFMSLIM_DBG("Read from %s", pgd?"PGD":"IFD");
	reg_addr = SLIM_SLAVE_REG_OFFSET + reg;

	for ( ; slim_read_tries != 0; slim_read_tries--) {
		mutex_lock(&btfmslim->xfer_lock);

		ret = slim_readb(pgd ? btfmslim->slim_pgd :
				&btfmslim->slim_ifd, reg_addr);
		BTFMSLIM_DBG("Read 0x%02x from reg 0x%x", ret, reg_addr);
		mutex_unlock(&btfmslim->xfer_lock);
		if (ret > 0)
			break;
		usleep_range(5000, 5100);
	}
	return ret;
}

int btfm_slim_enable_ch(struct btfmslim *btfmslim, struct btfmslim_ch *ch,
	uint8_t rxport, uint32_t rates, uint8_t nchan)
{
	int ret = -1;
	int i = 0;
	struct btfmslim_ch *chan = ch;
	int chipset_ver;

	if (!btfmslim || !ch)
		return -EINVAL;
	if (!btfmslim->slim_pgd)
		return -ENODEV;

	BTFMSLIM_DBG("port: %d ch: %d", ch->port, ch->ch);

	chan->dai.sruntime = slim_stream_allocate(btfmslim->slim_pgd, "BTFM_SLIM");
	if (chan->dai.sruntime == NULL) {
		BTFMSLIM_ERR("slim_stream_allocate failed");
		return -EINVAL;
	}
	chan->dai.sconfig.bps = btfmslim->bps;
	chan->dai.sconfig.direction = btfmslim->direction;
	chan->dai.sconfig.rate = rates;
	chan->dai.sconfig.ch_count = nchan;
	chan->dai.sconfig.chs = kcalloc(nchan, sizeof(unsigned int), GFP_KERNEL);
	if (!chan->dai.sconfig.chs)
		return -ENOMEM;

	for (i = 0; i < nchan; i++, ch++) {
		/* Enable port through registration setting */
		if (btfmslim->vendor_port_en) {
			ret = btfmslim->vendor_port_en(btfmslim, ch->port,
					rxport, 1);
			if (ret < 0) {
				BTFMSLIM_ERR("vendor_port_en failed ret[%d]",
					ret);
				goto error;
			}
		}
		chan->dai.sconfig.chs[i] = ch->ch;
		chan->dai.sconfig.port_mask |= BIT(ch->port);
	}

	/* Activate the channel immediately */
	BTFMSLIM_INFO("port: %d, ch: %d", chan->port, chan->ch);
	chipset_ver = btpower_get_chipset_version();
	BTFMSLIM_INFO("chipset soc version:%x", chipset_ver);

	/* for feedback channel, PCM bit should not be set */
	if (btfm_feedback_ch_setting) {
		BTFMSLIM_DBG("port open for feedback ch, not setting PCM bit");
		//prop.dataf = SLIM_CH_DATAF_NOT_DEFINED;
		/* reset so that next port open sets the data format properly */
		btfm_feedback_ch_setting = 0;
	}

	ret = slim_stream_prepare(chan->dai.sruntime, &chan->dai.sconfig);
	if (ret) {
		BTFMSLIM_ERR("slim_stream_prepare failed = %d", ret);
		goto error;
	}

	ret = slim_stream_enable(chan->dai.sruntime);
	if (ret) {
		BTFMSLIM_ERR("slim_stream_enable failed = %d", ret);
		goto error;
	}

	if (ret == 0)
		btfm_num_ports_open++;
	BTFMSLIM_INFO("btfm_num_ports_open: %d", btfm_num_ports_open);
	return ret;
error:
	BTFMSLIM_INFO("error %d while opening port, btfm_num_ports_open: %d",
			ret, btfm_num_ports_open);
	kfree(chan->dai.sconfig.chs);
	chan->dai.sconfig.chs = NULL;
	return ret;
}

int btfm_slim_disable_ch(struct btfmslim *btfmslim, struct btfmslim_ch *ch,
			uint8_t rxport, uint8_t nchan)
{
	int ret = -1;
	int i = 0;
	struct btfmslim_ch *chan = ch;
	int chipset_ver = 0;
	if (!btfmslim || !ch)
		return -EINVAL;

	BTFMSLIM_INFO("port:%d ", ch->port);
	if (ch->dai.sruntime == NULL) {
		BTFMSLIM_ERR("Channel not enabled yet. returning");
		return -EINVAL;
	}

	if (rxport && (btfmslim->sample_rate == 44100 ||
		btfmslim->sample_rate == 88200)) {
		BTFMSLIM_INFO("disconnecting the ports, removing the channel");
		/* disconnect the ports of the stream */
		ret = slim_stream_unprepare_disconnect_port(ch->dai.sruntime,
				true, false);
		if (ret != 0)
			BTFMSLIM_ERR("slim_stream_unprepare failed %d", ret);
	}

	ret = slim_stream_disable(ch->dai.sruntime);
	if (ret != 0) {
		BTFMSLIM_ERR("slim_stream_disable failed returned val = %d", ret);
		if ((btfmslim->sample_rate != 44100) && (btfmslim->sample_rate != 88200)) {
			/* disconnect the ports of the stream */
			ret = slim_stream_unprepare_disconnect_port(ch->dai.sruntime,
					true, false);
			if (ret != 0)
				BTFMSLIM_ERR("slim_stream_unprepare failed %d", ret);
		}
	}

	/* free the ports allocated to the stream */
	ret = slim_stream_unprepare_disconnect_port(ch->dai.sruntime, false, true);
	if (ret != 0)
		BTFMSLIM_ERR("slim_stream_unprepare failed returned val = %d", ret);

	/* Disable port through registration setting */
	for (i = 0; i < nchan; i++, chan++) {
		if (btfmslim->vendor_port_en) {
			ret = btfmslim->vendor_port_en(btfmslim, chan->port,
				rxport, 0);
			if (ret < 0) {
				BTFMSLIM_ERR("vendor_port_en failed [%d]", ret);
				break;
			}
		}
	}
	ch->dai.sconfig.port_mask = 0;
	if (ch->dai.sconfig.chs != NULL) {
		kfree(ch->dai.sconfig.chs);
		BTFMSLIM_INFO("setting ch->dai.sconfig.chs to NULL");
		ch->dai.sconfig.chs = NULL;
	} else
		BTFMSLIM_ERR("ch->dai.sconfig.chs is already NULL");

	if (btfm_num_ports_open > 0)
		btfm_num_ports_open--;

	if (ch->dai.sruntime != NULL) {
		slim_stream_free(ch->dai.sruntime);
		ch->dai.sruntime = NULL;
	}

	BTFMSLIM_INFO("btfm_num_ports_open: %d", btfm_num_ports_open);

	chipset_ver = btpower_get_chipset_version();

	if (btfm_num_ports_open == 0 && (chipset_ver == QCA_HSP_SOC_ID_0200 ||
		chipset_ver == QCA_HSP_SOC_ID_0210 ||
		chipset_ver == QCA_HSP_SOC_ID_1201 ||
		chipset_ver == QCA_HSP_SOC_ID_1211 ||
		chipset_ver == QCA_HAMILTON_SOC_ID_0100 ||
		chipset_ver == QCA_HAMILTON_SOC_ID_0101 ||
		chipset_ver == QCA_HAMILTON_SOC_ID_0200 ||
		chipset_ver == QCA_APACHE_SOC_ID_0100 ||
		chipset_ver == QCA_APACHE_SOC_ID_0110 ||
		chipset_ver == QCA_APACHE_SOC_ID_0121 ||
		chipset_ver == QCA_MOSELLE_SOC_ID_0100 ||
		chipset_ver == QCA_MOSELLE_SOC_ID_0110 ||
		chipset_ver == QCA_MOSELLE_SOC_ID_0120)) {
		BTFMSLIM_INFO("SB reset needed after all ports disabled, sleeping");
		msleep(DELAY_FOR_PORT_OPEN_MS);
	}

	return ret;
}

static int btfm_slim_alloc_port(struct btfmslim *btfmslim)
{
	int ret = -EINVAL, i;
	int  chipset_ver;
	struct btfmslim_ch *rx_chs;
	struct btfmslim_ch *tx_chs;

	if (!btfmslim)
		return ret;

	chipset_ver = btpower_get_chipset_version();
	BTFMSLIM_INFO("chipset soc version:%x", chipset_ver);

	rx_chs = btfmslim->rx_chs;
	tx_chs = btfmslim->tx_chs;
	if ((chipset_ver >=  QCA_CHEROKEE_SOC_ID_0310) &&
		(chipset_ver <=  QCA_CHEROKEE_SOC_ID_0320_UMC)) {
		for (i = 0; (tx_chs->port != BTFM_SLIM_PGD_PORT_LAST) &&
		(i < BTFM_SLIM_NUM_CODEC_DAIS); i++, tx_chs++) {
			if (tx_chs->port == SLAVE_SB_PGD_PORT_TX1_FM)
				tx_chs->port = CHRKVER3_SB_PGD_PORT_TX1_FM;
			else if (tx_chs->port == SLAVE_SB_PGD_PORT_TX2_FM)
				tx_chs->port = CHRKVER3_SB_PGD_PORT_TX2_FM;
			BTFMSLIM_INFO("Tx port:%d", tx_chs->port);
		}
		tx_chs = btfmslim->tx_chs;
	}
	if (!rx_chs || !tx_chs)
		return ret;

	return 0;
}

static int btfm_slim_get_logical_addr(struct slim_device *slim)
{
	int ret = 0;
	const unsigned long timeout = jiffies +
			      msecs_to_jiffies(SLIM_SLAVE_PRESENT_TIMEOUT);
	BTFMSLIM_INFO("");

	do {

		ret = slim_get_logical_addr(slim);
		if (!ret)  {
			BTFMSLIM_DBG("Assigned l-addr: 0x%x", slim->laddr);
			break;
		}
		/* Give SLIMBUS time to report present and be ready. */
		usleep_range(1000, 1100);
		BTFMSLIM_DBG("retyring get logical addr");
	} while (time_before(jiffies, timeout));
	return ret;
}

/* Product code of the chip's SLIMbus enumeration address, 0 if unknown */
static u16 btfm_slim_prod_code(int chipset_ver)
{
	switch (chipset_ver) {
	case QCA_HSP_SOC_ID_0100:
	case QCA_HSP_SOC_ID_0110:
	case QCA_HSP_SOC_ID_0200:
	case QCA_HSP_SOC_ID_0210:
	case QCA_HSP_SOC_ID_1201:
	case QCA_HSP_SOC_ID_1211:
		return SLIM_PROD_CODE;
	case QCA_MOSELLE_SOC_ID_0100:	/* WCN6750 */
	case QCA_MOSELLE_SOC_ID_0110:
	case QCA_MOSELLE_SOC_ID_0120:
		return 0x222;
	case QCA_HAMILTON_SOC_ID_0100:
	case QCA_HAMILTON_SOC_ID_0101:
	case QCA_HAMILTON_SOC_ID_0200:
	case QCA_CHEROKEE_SOC_ID_0200:
	case QCA_CHEROKEE_SOC_ID_0201:
	case QCA_CHEROKEE_SOC_ID_0210:
	case QCA_CHEROKEE_SOC_ID_0211:
	case QCA_CHEROKEE_SOC_ID_0310:
	case QCA_CHEROKEE_SOC_ID_0320:
	case QCA_CHEROKEE_SOC_ID_0320_UMC:
	case QCA_APACHE_SOC_ID_0100:
	case QCA_APACHE_SOC_ID_0110:
	case QCA_APACHE_SOC_ID_0120:
	case QCA_APACHE_SOC_ID_0121:
	case QCA_COMANCHE_SOC_ID_0101:
	case QCA_COMANCHE_SOC_ID_0110:
	case QCA_COMANCHE_SOC_ID_0120:
	case QCA_COMANCHE_SOC_ID_0130:
	case QCA_COMANCHE_SOC_ID_4130:
	case QCA_COMANCHE_SOC_ID_5120:
	case QCA_COMANCHE_SOC_ID_5130:
		return 0x220;
	default:
		return 0;
	}
}

static void btfm_slim_set_eaddr(struct slim_device *sdev, u16 prod_code,
				u8 dev_index)
{
	sdev->is_laddr_valid = false;
	sdev->e_addr.manf_id = SLIM_MANF_ID_QCOM;
	sdev->e_addr.prod_code = prod_code;
	sdev->e_addr.dev_index = dev_index;
	sdev->e_addr.instance = 0;
}

int btfm_slim_hw_init(struct btfmslim *btfmslim)
{
	struct slim_device *slim_ifd;
	int chipset_ver, ret;
	u16 prod_code;

	if (!btfmslim)
		return -EINVAL;

	mutex_lock(&btfmslim->io_lock);
	if (!btfmslim->slim_pgd) {
		ret = -ENODEV;
		goto out;
	}

	if (btfmslim->enabled) {
		BTFMSLIM_DBG("Already enabled");
		ret = 0;
		goto out;
	}

	/* The Bluetooth HAL reports it to btpower once the chip is on */
	chipset_ver = btpower_get_chipset_version();
	prod_code = btfm_slim_prod_code(chipset_ver);
	if (!prod_code) {
		BTFMSLIM_ERR("no known Bluetooth chip (version %x)", chipset_ver);
		ret = -ENODEV;
		goto out;
	}

	/*
	 * The interface device is not a child node and has no driver, it is
	 * needed only for its logical address and register access.
	 */
	slim_ifd = &btfmslim->slim_ifd;
	slim_ifd->dev.driver = NULL;
	slim_ifd->ctrl = btfmslim->slim_pgd->ctrl;
	slim_ifd->laddr = 0;
	btfm_slim_set_eaddr(btfmslim->slim_pgd, prod_code, 1);
	btfm_slim_set_eaddr(slim_ifd, prod_code, 0);

	/* Ported generic device first, then the interface device */
	ret = btfm_slim_get_logical_addr(btfmslim->slim_pgd);
	if (!ret)
		ret = btfm_slim_get_logical_addr(slim_ifd);
	if (ret) {
		BTFMSLIM_ERR("chip %x: no slimbus logical address: %d",
			     chipset_ver, ret);
		goto out;
	}

	ret = btfm_slim_alloc_port(btfmslim);
	if (ret)
		goto out;

	/* Start vendor specific initialization and get port information */
	if (btfmslim->vendor_init)
		ret = btfmslim->vendor_init(btfmslim);

	/* A failed open gets no shutdown call: enabled only on success */
	if (!ret)
		btfmslim->enabled = 1;
	BTFMSLIM_INFO("chip %x laddr pgd 0x%x ifd 0x%x: %d", chipset_ver,
		      btfmslim->slim_pgd->laddr, slim_ifd->laddr, ret);
out:
	mutex_unlock(&btfmslim->io_lock);
	return ret;
}

int btfm_slim_hw_deinit(struct btfmslim *btfmslim)
{
	int ret = 0;

	BTFMSLIM_INFO("");
	if (!btfmslim)
		return -EINVAL;

	if (!btfmslim->enabled) {
		BTFMSLIM_DBG("Already disabled");
		return 0;
	}
	mutex_lock(&btfmslim->io_lock);
	btfmslim->enabled = 0;
	mutex_unlock(&btfmslim->io_lock);
	return ret;
}

static int btfm_slim_status(struct slim_device *sdev,
				enum slim_device_status status)
{
	/*
	 * The ADSP went down: ask for the addresses again at the next open.
	 * No io_lock, the controller calls this with its own locks held.
	 */
	if (status == SLIM_DEVICE_STATUS_DOWN)
		WRITE_ONCE(btfm_slim_data.enabled, 0);

	return 0;
}

static int btfm_slim_probe(struct slim_device *slim)
{
	if (!slim->ctrl)
		return -EINVAL;

	/*
	 * The chip is off at this point. Claim a valid address so that the
	 * core does not query one and defer; hw_init asks for the real one.
	 */
	slim->is_laddr_valid = true;

	mutex_lock(&btfm_slim_data.io_lock);
	btfm_slim_data.slim_pgd = slim;
	mutex_unlock(&btfm_slim_data.io_lock);

	dev_info(&slim->dev, "Bluetooth SLIMbus device ready\n");
	return 0;
}

static void btfm_slim_remove(struct slim_device *slim)
{
	mutex_lock(&btfm_slim_data.io_lock);
	btfm_slim_data.enabled = 0;
	btfm_slim_data.slim_pgd = NULL;
	mutex_unlock(&btfm_slim_data.io_lock);
}

static const struct slim_device_id btfm_slim_id[] = {
	{
	.manf_id = SLIM_MANF_ID_QCOM,
	.prod_code = SLIM_PROD_CODE,
	.dev_index = 0x1,
	.instance = 0x0,
	},
	{
	.manf_id = SLIM_MANF_ID_QCOM,
	.prod_code = 0x220,
	.dev_index = 0x1,
	.instance = 0x0,
	},
	{ }
};

static struct slim_driver btfm_slim_driver = {
	.driver = {
		.name = "btfmslim-driver",
		.owner = THIS_MODULE,
		.suppress_bind_attrs = true,
	},
	.probe = btfm_slim_probe,
	.device_status = btfm_slim_status,
	.remove = btfm_slim_remove,
	.id_table = btfm_slim_id
};

static int btfm_codec_dev_probe(struct platform_device *pdev)
{
	btfm_slim_data.dev = &pdev->dev;
	platform_set_drvdata(pdev, &btfm_slim_data);

	return btfm_slim_register_codec(&btfm_slim_data);
}

/* Same name as the device, so that ASoC keeps it as the component name */
static struct platform_driver btfm_codec_dev_driver = {
	.driver = {
		.name = BTFMSLIM_DEV_NAME,
		.suppress_bind_attrs = true,
	},
	.probe = btfm_codec_dev_probe,
};

static int __init btfm_slim_init(void)
{
	struct platform_device *pdev;
	int ret;

	ret = platform_driver_register(&btfm_codec_dev_driver);
	if (ret)
		return ret;

	pdev = platform_device_register_simple(BTFMSLIM_DEV_NAME,
					       PLATFORM_DEVID_NONE, NULL, 0);
	if (IS_ERR(pdev)) {
		platform_driver_unregister(&btfm_codec_dev_driver);
		return PTR_ERR(pdev);
	}

	/* Without the SLIMbus driver the codec stays, its PCMs do not open */
	ret = slim_driver_register(&btfm_slim_driver);
	if (ret)
		BTFMSLIM_ERR("slim driver registration failed: %d", ret);

	return 0;
}
device_initcall(btfm_slim_init);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("BTFM Slimbus Slave driver");
