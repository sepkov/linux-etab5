// SPDX-License-Identifier: GPL-2.0-only
/*
 * arch/arm/mach-mediatek/platsmp.c
 *
 * Copyright (c) 2014 Mediatek Inc.
 * Author: Shunli Wang <shunli.wang@mediatek.com>
 *         Yingjoe Chen <yingjoe.chen@mediatek.com>
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/memblock.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/string.h>
#include <linux/threads.h>

extern void mt6592_secondary_startup(void);

#define MTK_MAX_CPU		8
#define MTK_SMP_REG_SIZE	0x1000

/* MT6592 CCI-400 / MCUCFG / SPM registers for dual-cluster bring-up */
#define MT6592_MCUCFG_BASE	0x10200000
#define MT6592_MP0_AXI_CONFIG	0x0018
#define MT6592_ACINACTM		BIT(4)

#define MT6592_CCI400_BASE	0x10390000
#define MT6592_CCI400_STATUS	0x000c
#define MT6592_CCI400_SI4_CTRL	0x5000

#define MT6592_SPM_BASE		0x10006000
#define MT6592_SPM_PWRON_CFG	0x0000
#define MT6592_SPM_MP1_FC0_PWR	0x02a0
#define MT6592_SPM_MP1_CPU_PWR	0x02b0
#define MT6592_SPM_MP1_FC0_L1	0x02c0
#define MT6592_SPM_PWR_STATUS	0x060c
#define MT6592_SPM_PWR_STATUS_S	0x0610
#define MT6592_SPM_PROJECT_CODE	0x0b16

#define SPM_PWR_RST_B		BIT(0)
#define SPM_PWR_ISO		BIT(1)
#define SPM_PWR_ON		BIT(2)
#define SPM_PWR_ON_S		BIT(3)
#define SPM_PWR_CLK_DIS		BIT(4)
#define SPM_SRAM_CKISO		BIT(5)
#define SPM_SRAM_ISOINT_B	BIT(6)
#define SPM_L1_PDN		BIT(0)
#define SPM_L1_PDN_ACK		BIT(8)

struct mtk_smp_boot_info {
	unsigned long smp_base;
	unsigned int jump_reg;
	unsigned int core_keys[MTK_MAX_CPU - 1];
	unsigned int core_regs[MTK_MAX_CPU - 1];
};

static const struct mtk_smp_boot_info mtk_mt8135_tz_boot = {
	0x80002000, 0x3fc,
	{ 0x534c4131, 0x4c415332, 0x41534c33 },
	{ 0x3f8, 0x3f8, 0x3f8 },
};

static const struct mtk_smp_boot_info mtk_mt6572_boot = {
	0x10001400, 0x08,
	{ 0x534c4131 },
	{ 0x0c },
};

static const struct mtk_smp_boot_info mtk_mt6589_boot = {
	0x10002000, 0x34,
	{ 0x534c4131, 0x4c415332, 0x41534c33 },
	{ 0x38, 0x3c, 0x40 },
};

static const struct mtk_smp_boot_info mtk_mt7623_boot = {
	0x10202000, 0x34,
	{ 0x534c4131, 0x4c415332, 0x41534c33 },
	{ 0x38, 0x3c, 0x40 },
};

static const struct mtk_smp_boot_info mtk_mt6592_boot = {
	0x10202000, 0x34,
	{ 0x534c4131, 0x4c415332, 0x41534c33,
	  0x534c4134, 0x4c415335, 0x41534c36, 0x534c4137 },
	{ 0x38, 0x38, 0x38, 0x3c, 0x3c, 0x3c, 0x3c },
};

static const struct of_device_id mtk_tz_smp_boot_infos[] __initconst = {
	{ .compatible   = "mediatek,mt8135", .data = &mtk_mt8135_tz_boot },
	{ .compatible   = "mediatek,mt8127", .data = &mtk_mt8135_tz_boot },
	{ .compatible   = "mediatek,mt2701", .data = &mtk_mt8135_tz_boot },
	{},
};

static const struct of_device_id mtk_smp_boot_infos[] __initconst = {
	{ .compatible   = "mediatek,mt6572", .data = &mtk_mt6572_boot },
	{ .compatible   = "mediatek,mt6582", .data = &mtk_mt7623_boot },
	{ .compatible   = "mediatek,mt6589", .data = &mtk_mt6589_boot },
	{ .compatible   = "mediatek,mt6592", .data = &mtk_mt6592_boot },
	{ .compatible   = "mediatek,mt7623", .data = &mtk_mt7623_boot },
	{ .compatible   = "mediatek,mt7629", .data = &mtk_mt7623_boot },
	{},
};

static void __init mt6592_prepare_clusters(void)
{
	void __iomem *mcucfg, *cci, *spm;
	u32 val;
	int i;

	/* Enable Cluster 0 (MP0) CCI-400 coherency & DVM */
	mcucfg = ioremap(MT6592_MCUCFG_BASE, 0x1000);
	cci = ioremap(MT6592_CCI400_BASE, 0x6000);
	if (mcucfg && cci) {
		val = readl(mcucfg + MT6592_MP0_AXI_CONFIG);
		writel(val & ~MT6592_ACINACTM, mcucfg + MT6592_MP0_AXI_CONFIG);

		asm volatile(
			"mrc p15, 0, %0, c1, c0, 1\n"
			"bic %0, %0, #(1 << 15)\n"
			"mcr p15, 0, %0, c1, c0, 1\n"
			: "=&r"(val) : : "cc");

		val = readl(cci + MT6592_CCI400_SI4_CTRL);
		writel(val | 0x3, cci + MT6592_CCI400_SI4_CTRL);
		while (readl(cci + MT6592_CCI400_STATUS) & 0x1)
			cpu_relax();
	}
	if (cci)
		iounmap(cci);
	if (mcucfg)
		iounmap(mcucfg);

	/* Release Cluster 1 (CPU4..CPU7) from SPM reset into BootROM WFE */
	spm = ioremap(MT6592_SPM_BASE, 0x1000);
	if (!spm)
		return;

	writel((MT6592_SPM_PROJECT_CODE << 16) | 1, spm + MT6592_SPM_PWRON_CFG);

	val = readl(spm + MT6592_SPM_MP1_CPU_PWR);
	writel(val & ~SPM_PWR_RST_B, spm + MT6592_SPM_MP1_CPU_PWR);
	writel(val | SPM_PWR_RST_B, spm + MT6592_SPM_MP1_CPU_PWR);

	for (i = 0; i < 4; i++) {
		void __iomem *pwr = spm + MT6592_SPM_MP1_FC0_PWR + 4 * i;
		void __iomem *l1  = spm + MT6592_SPM_MP1_FC0_L1 + 4 * i;
		u32 pwr_bit = BIT(19 - i);

		writel(readl(pwr) | SPM_PWR_ON, pwr);
		udelay(1);
		writel(readl(pwr) | SPM_PWR_ON_S, pwr);
		while (!(readl(spm + MT6592_SPM_PWR_STATUS) & pwr_bit) ||
		       !(readl(spm + MT6592_SPM_PWR_STATUS_S) & pwr_bit))
			cpu_relax();

		writel(readl(pwr) & ~SPM_PWR_CLK_DIS, pwr);

		writel(readl(l1) & ~SPM_L1_PDN, l1);
		while (readl(l1) & SPM_L1_PDN_ACK)
			cpu_relax();

		writel(readl(pwr) | SPM_SRAM_ISOINT_B, pwr);
		writel(readl(pwr) & ~SPM_SRAM_CKISO, pwr);

		writel(readl(pwr) & ~SPM_PWR_ISO, pwr);
		writel(readl(pwr) | SPM_PWR_RST_B, pwr);
	}

	udelay(50);
	iounmap(spm);
}

static void __iomem *mtk_smp_base;
static const struct mtk_smp_boot_info *mtk_smp_info;

static int mtk_boot_secondary(unsigned int cpu, struct task_struct *idle)
{
	if (!mtk_smp_base)
		return -EINVAL;

	if (!mtk_smp_info->core_keys[cpu-1])
		return -EINVAL;

	writel(mtk_smp_info->core_keys[cpu-1],
		mtk_smp_base + mtk_smp_info->core_regs[cpu-1]);

	arch_send_wakeup_ipi_mask(cpumask_of(cpu));

	return 0;
}

static void __init __mtk_smp_prepare_cpus(unsigned int max_cpus, int trustzone)
{
	int i, num;
	const struct of_device_id *infos;

	if (trustzone) {
		num = ARRAY_SIZE(mtk_tz_smp_boot_infos);
		infos = mtk_tz_smp_boot_infos;
	} else {
		num = ARRAY_SIZE(mtk_smp_boot_infos);
		infos = mtk_smp_boot_infos;
	}

	/* Find smp boot info for this SoC */
	for (i = 0; i < num; i++) {
		if (of_machine_is_compatible(infos[i].compatible)) {
			mtk_smp_info = infos[i].data;
			break;
		}
	}

	if (!mtk_smp_info) {
		pr_err("%s: Device is not supported\n", __func__);
		return;
	}

	if (trustzone) {
		/* smp_base(trustzone-bootinfo) is reserved by device tree */
		mtk_smp_base = phys_to_virt(mtk_smp_info->smp_base);
	} else {
		mtk_smp_base = ioremap(mtk_smp_info->smp_base, MTK_SMP_REG_SIZE);
		if (!mtk_smp_base) {
			pr_err("%s: Can't remap %lx\n", __func__,
				mtk_smp_info->smp_base);
			return;
		}
	}

	/*
	 * write the address of slave startup address into the system-wide
	 * jump register
	 */
	if (of_machine_is_compatible("mediatek,mt6592")) {
		writel(__pa_symbol(mt6592_secondary_startup),
		       mtk_smp_base + mtk_smp_info->jump_reg);
		mt6592_prepare_clusters();
	} else {
		writel_relaxed(__pa_symbol(secondary_startup_arm),
				mtk_smp_base + mtk_smp_info->jump_reg);
	}
}

static void __init mtk_tz_smp_prepare_cpus(unsigned int max_cpus)
{
	__mtk_smp_prepare_cpus(max_cpus, 1);
}

static void __init mtk_smp_prepare_cpus(unsigned int max_cpus)
{
	__mtk_smp_prepare_cpus(max_cpus, 0);
}

static const struct smp_operations mt81xx_tz_smp_ops __initconst = {
	.smp_prepare_cpus = mtk_tz_smp_prepare_cpus,
	.smp_boot_secondary = mtk_boot_secondary,
};
CPU_METHOD_OF_DECLARE(mt81xx_tz_smp, "mediatek,mt81xx-tz-smp", &mt81xx_tz_smp_ops);

static const struct smp_operations mt6589_smp_ops __initconst = {
	.smp_prepare_cpus = mtk_smp_prepare_cpus,
	.smp_boot_secondary = mtk_boot_secondary,
};
CPU_METHOD_OF_DECLARE(mt6589_smp, "mediatek,mt6589-smp", &mt6589_smp_ops);
