// SPDX-License-Identifier: GPL-2.0
/*
 * ALSA PCM and mixer driver for MediaTek MT6592 AFE + MT6322 PMIC audio codec
 * (with optional external speaker amplifier GPIO control, e.g. GM E-Tab 5 GPIO20).
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/gpio/consumer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/spinlock.h>
#include <sound/control.h>
#include <sound/core.h>
#include <sound/initval.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/tlv.h>

/* MT6592 AFE registers (base 0x11220000) */
#define AUDIOAFE_TOP_CON0		0x0000
#define AFE_DAC_CON0			0x0010
#define AFE_DAC_CON1			0x0014
#define AFE_CONN0			0x0020
#define AFE_CONN1			0x0024
#define AFE_CONN2			0x0028
#define AFE_CONN3			0x002c
#define AFE_I2S_CON1			0x0034
#define AFE_DL1_BASE			0x0040
#define AFE_DL1_CUR			0x0044
#define AFE_DL1_END			0x0048
#define AFE_CONN_24BIT			0x006c
#define AFE_ADDA_DL_SRC2_CON0		0x0108
#define AFE_ADDA_DL_SRC2_CON1		0x010c
#define AFE_ADDA_TOP_CON0		0x0120
#define AFE_ADDA_UL_DL_CON0		0x0124
#define AFE_PREDIS_CON0			0x0260
#define AFE_PREDIS_CON1			0x0264
#define AFE_IRQ_MCU_CON			0x03a0
#define AFE_IRQ_STATUS			0x03a4
#define AFE_IRQ_CLR			0x03a8
#define AFE_IRQ_CNT1			0x03ac
#define AFE_MEMIF_PBUF_SIZE		0x03d8

/* MT6322 PMIC registers (via pwrap regmap) */
#define PMIC_SPK_CON0			0x0052
#define PMIC_SPK_CON2			0x0056
#define PMIC_SPK_CON9			0x0064
#define PMIC_SPK_CON12			0x006a
#define PMIC_TOP_CKPDN0			0x0102
#define PMIC_TOP_CKPDN1_SET		0x010a
#define PMIC_TOP_CKPDN1_CLR		0x010c
#define PMIC_AUDTOP_CON0		0x0700
#define PMIC_AUDTOP_CON4		0x0708
#define PMIC_AUDTOP_CON5		0x070a
#define PMIC_AUDTOP_CON6		0x070c
#define PMIC_AUDTOP_CON7		0x070e

#define PMIC_ABB_AFE_CON0		0x4000
#define PMIC_ABB_AFE_CON1		0x4002
#define PMIC_ABB_AFE_CON3		0x4006
#define PMIC_ABB_AFE_CON4		0x4008
#define PMIC_ABB_AFE_CON10		0x4014
#define PMIC_ABB_AFE_CON11		0x4016
#define PMIC_ABB_AFE_PMIC_NEWIF_CFG0	0x4024
#define PMIC_ABB_AFE_TOP_CON0		0x402c

enum mt6592_spk_mode {
	MT6592_SPK_MODE_BOTH = 0,
	MT6592_SPK_MODE_EXTAMP_HP = 1,
	MT6592_SPK_MODE_INTERNAL_SPK = 2,
};

struct mt6592_audio {
	struct device *dev;
	void __iomem *afe_base;
	struct regmap *pmic_regmap;
	struct gpio_desc *spk_en_gpio;

	struct clk *clk_infra_audio;
	struct clk *clk_top_audio;
	struct clk *clk_top_audintbus;

	struct snd_card *card;
	struct snd_pcm *pcm;
	struct snd_pcm_substream *substream;

	struct mutex lock;	/* protects power/analog state */
	spinlock_t irq_lock;	/* protects trigger / IRQ registers */

	bool clks_enabled;
	bool hw_powered;
	bool running;

	dma_addr_t dma_addr;
	size_t buf_bytes;

	unsigned int rate;
	int volume;		/* 0..7 (-5..+9 dB) */
	bool muted;
	enum mt6592_spk_mode spk_mode;
};

static const DECLARE_TLV_DB_SCALE(mt6592_hp_tlv, -500, 200, 0);

static int mt6592_rate_to_afe_idx(unsigned int rate)
{
	switch (rate) {
	case 8000:
		return 0;
	case 11025:
		return 1;
	case 12000:
		return 2;
	case 16000:
		return 4;
	case 22050:
		return 5;
	case 24000:
		return 6;
	case 32000:
		return 8;
	case 44100:
		return 9;
	case 48000:
		return 10;
	default:
		return -EINVAL;
	}
}

static int mt6592_rate_to_newif_idx(unsigned int rate)
{
	switch (rate) {
	case 8000:
		return 0;
	case 11025:
		return 1;
	case 12000:
		return 2;
	case 16000:
		return 3;
	case 22050:
		return 4;
	case 24000:
		return 5;
	case 32000:
		return 6;
	case 44100:
		return 7;
	case 48000:
		return 8;
	default:
		return -EINVAL;
	}
}

static inline void afe_update_bits(struct mt6592_audio *priv, u32 reg,
				   u32 mask, u32 val)
{
	u32 tmp = readl(priv->afe_base + reg);

	tmp = (tmp & ~mask) | (val & mask);
	writel(tmp, priv->afe_base + reg);
}

static void pmic_top_ctl_trigger(struct mt6592_audio *priv)
{
	unsigned int val = 0;

	regmap_read(priv->pmic_regmap, PMIC_ABB_AFE_CON11, &val);
	regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON11, 0x0100,
			   ((val & 0x0001) ? 0 : 1) << 8);
}

static void pmic_dc_change_trigger(struct mt6592_audio *priv)
{
	unsigned int val = 0;

	regmap_read(priv->pmic_regmap, PMIC_ABB_AFE_CON11, &val);
	regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON11, 0x0200,
			   ((val & 0x0002) ? 0 : 1) << 9);
}

static int mt6592_clks_on(struct mt6592_audio *priv)
{
	int ret;

	if (priv->clks_enabled)
		return 0;

	ret = clk_prepare_enable(priv->clk_top_audintbus);
	if (ret)
		return ret;

	ret = clk_prepare_enable(priv->clk_top_audio);
	if (ret)
		goto err_top_audintbus;

	ret = clk_prepare_enable(priv->clk_infra_audio);
	if (ret)
		goto err_top_audio;

	writel(0x60004000, priv->afe_base + AUDIOAFE_TOP_CON0);
	priv->clks_enabled = true;
	return 0;

err_top_audio:
	clk_disable_unprepare(priv->clk_top_audio);
err_top_audintbus:
	clk_disable_unprepare(priv->clk_top_audintbus);
	return ret;
}

static void mt6592_clks_off(struct mt6592_audio *priv)
{
	if (!priv->clks_enabled)
		return;

	afe_update_bits(priv, AUDIOAFE_TOP_CON0, 0x00004044, 0x00004044);
	clk_disable_unprepare(priv->clk_infra_audio);
	clk_disable_unprepare(priv->clk_top_audio);
	clk_disable_unprepare(priv->clk_top_audintbus);
	priv->clks_enabled = false;
}

static void mt6592_apply_gain_and_mute_locked(struct mt6592_audio *priv)
{
	unsigned int hp_reg, spk_idx;

	if (!priv->hw_powered)
		return;

	if (priv->muted) {
		hp_reg = 0x0014;
		spk_idx = 0; /* mute */
	} else {
		unsigned int v = clamp_t(unsigned int, priv->volume, 0, 7);

		hp_reg = (v << 12) | (v << 8) | 0x0014;
		spk_idx = 1 + (v * 12) / 7; /* 1..13 (0..+15 dB) */
	}

	if (priv->spk_mode != MT6592_SPK_MODE_INTERNAL_SPK)
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON5, hp_reg);

	if (priv->spk_mode != MT6592_SPK_MODE_EXTAMP_HP) {
		regmap_update_bits(priv->pmic_regmap, PMIC_SPK_CON9, 0x0f00,
				   spk_idx << 8);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON7,
			     priv->muted ? 0x2400 : 0x35b0);
	}

	if (priv->spk_en_gpio)
		gpiod_set_value_cansleep(priv->spk_en_gpio,
					 priv->muted ? 0 : 1);
}

static void mt6592_hw_power_off(struct mt6592_audio *priv);

static int mt6592_hw_power_on(struct mt6592_audio *priv,
			      struct snd_pcm_substream *substream)
{
	struct snd_pcm_runtime *runtime = substream->runtime;
	int afe_idx = mt6592_rate_to_afe_idx(runtime->rate);
	int newif_idx = mt6592_rate_to_newif_idx(runtime->rate);
	u32 dl_src2_con0;
	u32 i2s_con1;
	unsigned int hp_reg, spk_idx;
	int ret;

	if (afe_idx < 0 || newif_idx < 0)
		return -EINVAL;

	if (priv->hw_powered && priv->rate == runtime->rate) {
		/* Re-program DMA pointers & period counter in case buffer changed */
		writel(lower_32_bits(priv->dma_addr), priv->afe_base + AFE_DL1_BASE);
		writel(lower_32_bits(priv->dma_addr + priv->buf_bytes - 1),
		       priv->afe_base + AFE_DL1_END);
		writel(runtime->period_size, priv->afe_base + AFE_IRQ_CNT1);
		mt6592_apply_gain_and_mute_locked(priv);
		return 0;
	}

	if (priv->hw_powered)
		mt6592_hw_power_off(priv);

	ret = mt6592_clks_on(priv);
	if (ret)
		return ret;

	/* 1. PMIC audio clock & digital AFE downlink */
	regmap_update_bits(priv->pmic_regmap, PMIC_TOP_CKPDN0, 0x0001, 0x0001);
	regmap_write(priv->pmic_regmap, PMIC_TOP_CKPDN1_CLR, 0x0100);
	regmap_write(priv->pmic_regmap, PMIC_ABB_AFE_PMIC_NEWIF_CFG0,
		     (newif_idx << 12) | 0x0330);
	regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON1, 0x000f, afe_idx);
	if (priv->spk_mode != MT6592_SPK_MODE_INTERNAL_SPK) {
		regmap_write(priv->pmic_regmap, PMIC_ABB_AFE_CON3, 0);
		regmap_write(priv->pmic_regmap, PMIC_ABB_AFE_CON4, 0);
		regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON10,
				   0x0001, 0x0001);
		pmic_dc_change_trigger(priv);
	}
	pmic_top_ctl_trigger(priv);
	regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON0, 0x0001, 0x0001);

	/* 2. AFE digital routing, ADDA DL, and DL1 DMA setup */
	afe_update_bits(priv, AFE_MEMIF_PBUF_SIZE, 0x00030000, 0);
	afe_update_bits(priv, AFE_DAC_CON1, 0x0020000f, afe_idx);
	afe_update_bits(priv, AFE_CONN_24BIT, BIT(3) | BIT(4), 0);

	afe_update_bits(priv, AFE_CONN1, BIT(21), BIT(21));	/* I05 -> O03 */
	afe_update_bits(priv, AFE_CONN2, BIT(6), BIT(6));	/* I06 -> O04 */

	writel(0, priv->afe_base + AFE_PREDIS_CON0);
	writel(0, priv->afe_base + AFE_PREDIS_CON1);
	writel(0, priv->afe_base + AFE_ADDA_TOP_CON0);
	writel(0xf74f0000, priv->afe_base + AFE_ADDA_DL_SRC2_CON1);

	dl_src2_con0 = (newif_idx << 28) | (0x3 << 24) | (0x3 << 11) | BIT(1);
	if (runtime->rate == 8000 || runtime->rate == 16000)
		dl_src2_con0 |= BIT(5);
	writel(dl_src2_con0, priv->afe_base + AFE_ADDA_DL_SRC2_CON0);
	writel(dl_src2_con0 | BIT(0), priv->afe_base + AFE_ADDA_DL_SRC2_CON0);

	i2s_con1 = (afe_idx << 8) | BIT(3) | BIT(0);
	writel(i2s_con1, priv->afe_base + AFE_I2S_CON1);
	afe_update_bits(priv, AFE_ADDA_UL_DL_CON0, BIT(0), BIT(0));

	writel(lower_32_bits(priv->dma_addr), priv->afe_base + AFE_DL1_BASE);
	writel(lower_32_bits(priv->dma_addr + priv->buf_bytes - 1),
	       priv->afe_base + AFE_DL1_END);
	writel(runtime->period_size, priv->afe_base + AFE_IRQ_CNT1);
	afe_update_bits(priv, AFE_IRQ_MCU_CON, 0x00f0, afe_idx << 4);

	/* 3. PMIC analog audio & speaker stages */
	regmap_update_bits(priv->pmic_regmap, PMIC_AUDTOP_CON0, 0xf000, 0x7000);

	if (priv->muted) {
		hp_reg = 0x0014;
		spk_idx = 0;
	} else {
		unsigned int v = clamp_t(unsigned int, priv->volume, 0, 7);

		hp_reg = (v << 12) | (v << 8) | 0x0014;
		spk_idx = 1 + (v * 12) / 7;
	}

	if (priv->spk_mode == MT6592_SPK_MODE_INTERNAL_SPK) {
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON7, 0x2400);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON6, 0xb7f6);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON4, 0x0014);
		usleep_range(10000, 12000);
	} else {
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON6, 0xf7f2);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON5, 0x0014);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON4, 0x007c);
		usleep_range(10000, 12000);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON6, 0xf5ba);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON5, hp_reg);
	}

	if (priv->spk_mode != MT6592_SPK_MODE_EXTAMP_HP) {
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON7, 0x3550);
		regmap_write(priv->pmic_regmap, PMIC_TOP_CKPDN1_CLR, 0x000e);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON2, 0x0214);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON9, spk_idx << 8);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON0, 0x3008);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON0, 0x3009);
		usleep_range(5000, 6000);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON0, 0x3001);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON12, 0x0a00);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON7,
			     priv->muted ? 0x2400 : 0x35b0);
	}

	/* 4. External speaker amplifier GPIO20 */
	if (priv->spk_en_gpio && !priv->muted) {
		gpiod_set_value_cansleep(priv->spk_en_gpio, 1);
		msleep(10);
	}

	priv->rate = runtime->rate;
	priv->hw_powered = true;
	return 0;
}

static void mt6592_hw_power_off(struct mt6592_audio *priv)
{
	if (!priv->hw_powered)
		return;

	/* 1. Disable external speaker amp first to avoid pop */
	if (priv->spk_en_gpio) {
		gpiod_set_value_cansleep(priv->spk_en_gpio, 0);
		usleep_range(2000, 3000);
	}

	/* 2. Power down PMIC analog & speaker amp */
	if (priv->spk_mode != MT6592_SPK_MODE_EXTAMP_HP) {
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON0, 0x0004);
		regmap_write(priv->pmic_regmap, PMIC_SPK_CON12, 0x0000);
		regmap_write(priv->pmic_regmap, PMIC_TOP_CKPDN1_SET, 0x000e);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON7, 0x2500);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON7, 0x2400);
	}
	if (priv->spk_mode != MT6592_SPK_MODE_INTERNAL_SPK) {
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON5, 0x0014);
		regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON6, 0xf7f2);
	}
	regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON4, 0x0000);
	regmap_update_bits(priv->pmic_regmap, PMIC_AUDTOP_CON0, 0x1000, 0x0000);
	regmap_write(priv->pmic_regmap, PMIC_AUDTOP_CON6, 0x37e2);

	/* 3. Power down PMIC digital AFE & audio clock */
	regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON0, 0x0001, 0x0000);
	pmic_top_ctl_trigger(priv);
	if (priv->spk_mode != MT6592_SPK_MODE_INTERNAL_SPK) {
		regmap_write(priv->pmic_regmap, PMIC_ABB_AFE_CON3, 0);
		regmap_write(priv->pmic_regmap, PMIC_ABB_AFE_CON4, 0);
		regmap_update_bits(priv->pmic_regmap, PMIC_ABB_AFE_CON10,
				   0x0001, 0x0000);
		pmic_dc_change_trigger(priv);
	}
	regmap_write(priv->pmic_regmap, PMIC_TOP_CKPDN1_SET, 0x0100);
	regmap_update_bits(priv->pmic_regmap, PMIC_TOP_CKPDN0, 0x0001, 0x0000);

	/* 4. Power down AFE digital blocks & clocks */
	if (priv->clks_enabled) {
		afe_update_bits(priv, AFE_ADDA_UL_DL_CON0, BIT(0), 0);
		afe_update_bits(priv, AFE_ADDA_DL_SRC2_CON0, BIT(0), 0);
		afe_update_bits(priv, AFE_I2S_CON1, BIT(0), 0);
		afe_update_bits(priv, AFE_CONN1, BIT(21), 0);
		afe_update_bits(priv, AFE_CONN2, BIT(6), 0);
		mt6592_clks_off(priv);
	}

	priv->hw_powered = false;
	priv->rate = 0;
}

static const struct snd_pcm_hardware mt6592_pcm_hw = {
	.info = SNDRV_PCM_INFO_MMAP |
		SNDRV_PCM_INFO_MMAP_VALID |
		SNDRV_PCM_INFO_INTERLEAVED |
		SNDRV_PCM_INFO_BLOCK_TRANSFER,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_8000_48000,
	.rate_min = 8000,
	.rate_max = 48000,
	.channels_min = 2,
	.channels_max = 2,
	.buffer_bytes_max = 128 * 1024,
	.period_bytes_min = 1024,
	.period_bytes_max = 64 * 1024,
	.periods_min = 2,
	.periods_max = 32,
};

static int mt6592_pcm_open(struct snd_pcm_substream *substream)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);
	struct snd_pcm_runtime *runtime = substream->runtime;
	int ret;

	runtime->hw = mt6592_pcm_hw;

	/* DL1 DMA requires 8-byte alignment; enforce 16-byte step for safety */
	ret = snd_pcm_hw_constraint_step(runtime, 0,
					 SNDRV_PCM_HW_PARAM_BUFFER_BYTES, 16);
	if (ret < 0)
		return ret;

	ret = snd_pcm_hw_constraint_step(runtime, 0,
					 SNDRV_PCM_HW_PARAM_PERIOD_BYTES, 16);
	if (ret < 0)
		return ret;

	mutex_lock(&priv->lock);
	priv->substream = substream;
	mutex_unlock(&priv->lock);
	return 0;
}

static int mt6592_pcm_close(struct snd_pcm_substream *substream)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);

	mutex_lock(&priv->lock);
	mt6592_hw_power_off(priv);
	priv->substream = NULL;
	mutex_unlock(&priv->lock);
	return 0;
}

static int mt6592_pcm_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);

	priv->dma_addr = substream->runtime->dma_addr;
	priv->buf_bytes = params_buffer_bytes(params);
	return 0;
}

static int mt6592_pcm_hw_free(struct snd_pcm_substream *substream)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);

	mutex_lock(&priv->lock);
	mt6592_hw_power_off(priv);
	mutex_unlock(&priv->lock);
	return 0;
}

static int mt6592_pcm_prepare(struct snd_pcm_substream *substream)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);
	int ret;

	mutex_lock(&priv->lock);
	priv->dma_addr = substream->runtime->dma_addr;
	priv->buf_bytes = snd_pcm_lib_buffer_bytes(substream);
	ret = mt6592_hw_power_on(priv, substream);
	mutex_unlock(&priv->lock);
	return ret;
}

static int mt6592_pcm_trigger(struct snd_pcm_substream *substream, int cmd)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);
	unsigned long flags;
	int ret = 0;

	spin_lock_irqsave(&priv->irq_lock, flags);
	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_RESUME:
		writel(0xff, priv->afe_base + AFE_IRQ_CLR);
		afe_update_bits(priv, AFE_IRQ_MCU_CON, BIT(0), BIT(0));
		afe_update_bits(priv, AFE_DAC_CON0, BIT(1) | BIT(0),
				BIT(1) | BIT(0));
		priv->running = true;
		break;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		priv->running = false;
		afe_update_bits(priv, AFE_DAC_CON0, BIT(1) | BIT(0), 0);
		afe_update_bits(priv, AFE_IRQ_MCU_CON, BIT(0), 0);
		writel(0xff, priv->afe_base + AFE_IRQ_CLR);
		break;
	default:
		ret = -EINVAL;
		break;
	}
	spin_unlock_irqrestore(&priv->irq_lock, flags);

	return ret;
}

static snd_pcm_uframes_t mt6592_pcm_pointer(struct snd_pcm_substream *substream)
{
	struct mt6592_audio *priv = snd_pcm_substream_chip(substream);
	struct snd_pcm_runtime *runtime = substream->runtime;
	u32 cur;
	size_t offset;

	if (!priv->clks_enabled || !priv->dma_addr || !priv->buf_bytes)
		return 0;

	cur = readl(priv->afe_base + AFE_DL1_CUR);
	if (cur < priv->dma_addr || cur >= priv->dma_addr + priv->buf_bytes)
		offset = 0;
	else
		offset = cur - priv->dma_addr;

	return bytes_to_frames(runtime, offset);
}

static const struct snd_pcm_ops mt6592_pcm_ops = {
	.open = mt6592_pcm_open,
	.close = mt6592_pcm_close,
	.hw_params = mt6592_pcm_hw_params,
	.hw_free = mt6592_pcm_hw_free,
	.prepare = mt6592_pcm_prepare,
	.trigger = mt6592_pcm_trigger,
	.pointer = mt6592_pcm_pointer,
};

static irqreturn_t mt6592_afe_irq(int irq, void *dev_id)
{
	struct mt6592_audio *priv = dev_id;
	struct snd_pcm_substream *substream = NULL;
	unsigned long flags;
	u32 status;

	spin_lock_irqsave(&priv->irq_lock, flags);
	if (!priv->clks_enabled) {
		spin_unlock_irqrestore(&priv->irq_lock, flags);
		return IRQ_NONE;
	}

	status = readl(priv->afe_base + AFE_IRQ_STATUS) & 0xf;
	if (!status) {
		writel(0x7f, priv->afe_base + AFE_IRQ_CLR);
		spin_unlock_irqrestore(&priv->irq_lock, flags);
		return IRQ_HANDLED;
	}

	writel(status, priv->afe_base + AFE_IRQ_CLR);
	if ((status & BIT(0)) && priv->running)
		substream = priv->substream;
	spin_unlock_irqrestore(&priv->irq_lock, flags);

	if (substream)
		snd_pcm_period_elapsed(substream);

	return IRQ_HANDLED;
}

static int mt6592_vol_info(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	uinfo->count = 1;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = 7;
	return 0;
}

static int mt6592_vol_get(struct snd_kcontrol *kcontrol,
			  struct snd_ctl_elem_value *ucontrol)
{
	struct mt6592_audio *priv = snd_kcontrol_chip(kcontrol);

	mutex_lock(&priv->lock);
	ucontrol->value.integer.value[0] = priv->volume;
	mutex_unlock(&priv->lock);
	return 0;
}

static int mt6592_vol_put(struct snd_kcontrol *kcontrol,
			  struct snd_ctl_elem_value *ucontrol)
{
	struct mt6592_audio *priv = snd_kcontrol_chip(kcontrol);
	long val = ucontrol->value.integer.value[0];
	int changed = 0;

	if (val < 0 || val > 7)
		return -EINVAL;

	mutex_lock(&priv->lock);
	if (priv->volume != val) {
		priv->volume = val;
		mt6592_apply_gain_and_mute_locked(priv);
		changed = 1;
	}
	mutex_unlock(&priv->lock);
	return changed;
}

static int mt6592_mute_info(struct snd_kcontrol *kcontrol,
			    struct snd_ctl_elem_info *uinfo)
{
	uinfo->type = SNDRV_CTL_ELEM_TYPE_BOOLEAN;
	uinfo->count = 1;
	uinfo->value.integer.min = 0;
	uinfo->value.integer.max = 1;
	return 0;
}

static int mt6592_mute_get(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_value *ucontrol)
{
	struct mt6592_audio *priv = snd_kcontrol_chip(kcontrol);

	mutex_lock(&priv->lock);
	ucontrol->value.integer.value[0] = priv->muted ? 0 : 1;
	mutex_unlock(&priv->lock);
	return 0;
}

static int mt6592_mute_put(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_value *ucontrol)
{
	struct mt6592_audio *priv = snd_kcontrol_chip(kcontrol);
	bool unmuted = !!ucontrol->value.integer.value[0];
	int changed = 0;

	mutex_lock(&priv->lock);
	if (priv->muted != !unmuted) {
		priv->muted = !unmuted;
		mt6592_apply_gain_and_mute_locked(priv);
		changed = 1;
	}
	mutex_unlock(&priv->lock);
	return changed;
}

static const char * const mt6592_spk_mode_texts[] = {
	"Both",
	"ExtAmp-HP",
	"Internal-SPK",
};

static int mt6592_mode_info(struct snd_kcontrol *kcontrol,
			    struct snd_ctl_elem_info *uinfo)
{
	return snd_ctl_enum_info(uinfo, 1, ARRAY_SIZE(mt6592_spk_mode_texts),
				 mt6592_spk_mode_texts);
}

static int mt6592_mode_get(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_value *ucontrol)
{
	struct mt6592_audio *priv = snd_kcontrol_chip(kcontrol);

	mutex_lock(&priv->lock);
	ucontrol->value.enumerated.item[0] = priv->spk_mode;
	mutex_unlock(&priv->lock);
	return 0;
}

static int mt6592_mode_put(struct snd_kcontrol *kcontrol,
			   struct snd_ctl_elem_value *ucontrol)
{
	struct mt6592_audio *priv = snd_kcontrol_chip(kcontrol);
	unsigned int val = ucontrol->value.enumerated.item[0];
	int changed = 0;

	if (val >= ARRAY_SIZE(mt6592_spk_mode_texts))
		return -EINVAL;

	mutex_lock(&priv->lock);
	if (priv->spk_mode != val) {
		priv->spk_mode = val;
		changed = 1;
	}
	mutex_unlock(&priv->lock);
	return changed;
}

static const struct snd_kcontrol_new mt6592_controls[] = {
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Master Playback Volume",
		.access = SNDRV_CTL_ELEM_ACCESS_READWRITE |
			  SNDRV_CTL_ELEM_ACCESS_TLV_READ,
		.info = mt6592_vol_info,
		.get = mt6592_vol_get,
		.put = mt6592_vol_put,
		.tlv = { .p = mt6592_hp_tlv },
	},
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Master Playback Switch",
		.info = mt6592_mute_info,
		.get = mt6592_mute_get,
		.put = mt6592_mute_put,
	},
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Speaker Output Mode",
		.info = mt6592_mode_info,
		.get = mt6592_mode_get,
		.put = mt6592_mode_put,
	},
};

static int mt6592_audio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mt6592_audio *priv;
	struct device_node *pwrap_node;
	struct platform_device *pwrap_pdev;
	struct regmap *pmic_regmap = NULL;
	struct snd_card *card;
	struct snd_pcm *pcm;
	int irq, ret;
	unsigned int i;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = dev;
	priv->volume = 5;
	priv->muted = false;
	priv->spk_mode = MT6592_SPK_MODE_BOTH;
	mutex_init(&priv->lock);
	spin_lock_init(&priv->irq_lock);

	priv->afe_base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(priv->afe_base))
		return PTR_ERR(priv->afe_base);

	pwrap_node = of_parse_phandle(dev->of_node, "mediatek,pwrap-regmap", 0);
	if (!pwrap_node)
		return dev_err_probe(dev, -ENODEV,
				     "missing mediatek,pwrap-regmap property\n");

	pwrap_pdev = of_find_device_by_node(pwrap_node);
	of_node_put(pwrap_node);
	if (pwrap_pdev) {
		pmic_regmap = dev_get_regmap(&pwrap_pdev->dev, NULL);
		put_device(&pwrap_pdev->dev);
	}
	if (!pmic_regmap)
		return dev_err_probe(dev, -EPROBE_DEFER,
				     "pwrap regmap not ready\n");
	priv->pmic_regmap = pmic_regmap;

	priv->clk_infra_audio = devm_clk_get(dev, "infra_audio");
	if (IS_ERR(priv->clk_infra_audio))
		return dev_err_probe(dev, PTR_ERR(priv->clk_infra_audio),
				     "failed to get infra_audio clock\n");

	priv->clk_top_audio = devm_clk_get(dev, "top_audio");
	if (IS_ERR(priv->clk_top_audio))
		return dev_err_probe(dev, PTR_ERR(priv->clk_top_audio),
				     "failed to get top_audio clock\n");

	priv->clk_top_audintbus = devm_clk_get(dev, "top_audintbus");
	if (IS_ERR(priv->clk_top_audintbus))
		return dev_err_probe(dev, PTR_ERR(priv->clk_top_audintbus),
				     "failed to get top_audintbus clock\n");

	priv->spk_en_gpio = devm_gpiod_get_optional(dev, "spk-en", GPIOD_OUT_LOW);
	if (IS_ERR(priv->spk_en_gpio))
		return dev_err_probe(dev, PTR_ERR(priv->spk_en_gpio),
				     "failed to get spk-en GPIO\n");

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return dev_err_probe(dev, ret, "failed to set 32-bit DMA mask\n");

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	ret = devm_request_irq(dev, irq, mt6592_afe_irq, IRQF_TRIGGER_LOW,
			       dev_name(dev), priv);
	if (ret)
		return dev_err_probe(dev, ret, "failed to request IRQ %d\n", irq);

	ret = snd_card_new(dev, SNDRV_DEFAULT_IDX1, "MT6592Audio", THIS_MODULE,
			   0, &card);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to create snd_card\n");

	priv->card = card;
	strscpy(card->driver, "MT6592-Audio", sizeof(card->driver));
	strscpy(card->shortname, "MT6592-Audio", sizeof(card->shortname));
	strscpy(card->longname, "MT6592 AFE + MT6322 Audio", sizeof(card->longname));

	ret = snd_pcm_new(card, "MT6592 DL1", 0, 1, 0, &pcm);
	if (ret < 0)
		goto err_card;

	priv->pcm = pcm;
	pcm->private_data = priv;
	strscpy(pcm->name, "MT6592 DL1", sizeof(pcm->name));
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_PLAYBACK, &mt6592_pcm_ops);
	snd_pcm_set_managed_buffer_all(pcm, SNDRV_DMA_TYPE_DEV, dev,
				       64 * 1024, 128 * 1024);

	for (i = 0; i < ARRAY_SIZE(mt6592_controls); i++) {
		ret = snd_ctl_add(card, snd_ctl_new1(&mt6592_controls[i], priv));
		if (ret < 0)
			goto err_card;
	}

	ret = snd_card_register(card);
	if (ret < 0)
		goto err_card;

	platform_set_drvdata(pdev, priv);
	dev_info(dev, "MT6592 AFE + MT6322 ALSA audio registered (spk-en %s)\n",
		 priv->spk_en_gpio ? "present" : "none");
	return 0;

err_card:
	snd_card_free(card);
	return ret;
}

static void mt6592_audio_remove(struct platform_device *pdev)
{
	struct mt6592_audio *priv = platform_get_drvdata(pdev);

	snd_card_free(priv->card);
	mutex_lock(&priv->lock);
	mt6592_hw_power_off(priv);
	mutex_unlock(&priv->lock);
}

static void mt6592_audio_shutdown(struct platform_device *pdev)
{
	struct mt6592_audio *priv = platform_get_drvdata(pdev);

	if (priv->spk_en_gpio)
		gpiod_set_value_cansleep(priv->spk_en_gpio, 0);
}

static const struct of_device_id mt6592_audio_of_match[] = {
	{ .compatible = "mediatek,mt6592-afe" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6592_audio_of_match);

static struct platform_driver mt6592_audio_driver = {
	.probe = mt6592_audio_probe,
	.remove = mt6592_audio_remove,
	.shutdown = mt6592_audio_shutdown,
	.driver = {
		.name = "mt6592-audio",
		.of_match_table = mt6592_audio_of_match,
	},
};
module_platform_driver(mt6592_audio_driver);

MODULE_DESCRIPTION("MediaTek MT6592 AFE + MT6322 ALSA Audio Driver");
MODULE_LICENSE("GPL");
