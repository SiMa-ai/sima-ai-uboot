#include <cpu.h>
#include <console.h>
#include <init.h>
#include <net.h>
#include <cpu_func.h>
#include <dm.h>
#include <debug_uart.h>
#include <blk.h>
#include <blkmap.h>
#include <env.h>
#include <fs.h>
#include <image.h>
#include <mapmem.h>
#include <part.h>
#include <vsprintf.h>
#include <dm/ofnode.h>
#include <version_string.h>
#include <asm/global_data.h>
#include <asm/armv8/mmu.h>
#include <asm/arch/simaai_ddr_utils.h>
#include <asm/arch/ddr_tuning.h>
#include <asm/arch/modalix/prc_addr_map.h>
#include <asm/arch/modalix/sio_addr_map.h>
#include <asm/arch/modalix/gpio_addr_map.h>
#include <asm/arch/modalix/mlsoc_addr_map_defines.h>
#include <asm/system.h>
#include <linux/delay.h>
#include <linux/libfdt.h>
#ifdef CONFIG_OF_BOARD_SETUP
#include <linux/sizes.h>
#endif

#define modalix_writel(A, T, V) *(( volatile T *)(A)) = (V)
#define UART2_DIV_INDEX		8
#define UART2_DIV_VALUE		1
#define SIMAAI_SIODIV_EN	BIT(31)

extern const boardinfo_t boardinfo_modalix_dvt;
extern const boardinfo_t boardinfo_modalix_hhhl;
extern const boardinfo_t boardinfo_modalix_som;
extern const boardinfo_t boardinfo_modalix_som_v2;
extern const boardinfo_t boardinfo_modalix_som_micronFlash;
extern const boardinfo_t boardinfo_modalix_som_8g;
extern const boardinfo_t boardinfo_modalix_som_8g_hdmi;
extern const boardinfo_t boardinfo_modalix_som_8g_x64;
extern const boardinfo_t boardinfo_modalix_som_16g;
extern const boardinfo_t boardinfo_modalix_som_16g_nohdmi;
extern const boardinfo_t boardinfo_modalix_som_16g_nohdmi_nouart1;
extern const boardinfo_t boardinfo_modalix_som_8g_hdmi_nouart1;
extern const boardinfo_t boardinfo_modalix_som_8g_x64_nouart1;
extern const boardinfo_t boardinfo_modalix_som_16g_nouart1;
extern const boardinfo_t boardinfo_modalix_vdk;
extern const boardinfo_t boardinfo_modalix_hhhl_x16;
extern const boardinfo_t boardinfo_modalix_hhhl_v2;
extern const boardinfo_t boardinfo_modalix_hhhl_v2_1r;
extern const boardinfo_t boardinfo_modalix_hhhl_v2_1r_wnb;
extern const boardinfo_t boardinfo_modalix_hhhl_v2_8g;
extern const boardinfo_t boardinfo_modalix_zebu;
extern const boardinfo_t boardinfo_modalix_zebu_basic;
extern const boardinfo_t boardinfo_modalix_zebu_pcie;
extern const boardinfo_t boardinfo_modalix_zebu_eth;
extern const boardinfo_t boardinfo_modalix_zebu_mipi;
extern const boardinfo_t boardinfo_modalix_kontron;
extern const boardinfo_t boardinfo_modalix_kontron_16g;

static const boardinfo_t* boards[] = {
	&boardinfo_modalix_dvt,
	&boardinfo_modalix_hhhl,
	&boardinfo_modalix_som,
	&boardinfo_modalix_som_v2,
	&boardinfo_modalix_som_micronFlash,
	&boardinfo_modalix_som_8g,
	&boardinfo_modalix_som_8g_hdmi,
	&boardinfo_modalix_som_8g_x64,
	&boardinfo_modalix_som_16g,
	&boardinfo_modalix_som_16g_nohdmi,
	&boardinfo_modalix_som_16g_nohdmi_nouart1,
	&boardinfo_modalix_som_8g_hdmi_nouart1,
	&boardinfo_modalix_som_8g_x64_nouart1,
	&boardinfo_modalix_som_16g_nouart1,
	&boardinfo_modalix_vdk,
	&boardinfo_modalix_hhhl_x16,
	&boardinfo_modalix_hhhl_v2,
	&boardinfo_modalix_hhhl_v2_1r,
	&boardinfo_modalix_hhhl_v2_1r_wnb,
	&boardinfo_modalix_hhhl_v2_8g,
	&boardinfo_modalix_zebu,
	&boardinfo_modalix_zebu_basic,
	&boardinfo_modalix_zebu_pcie,
	&boardinfo_modalix_zebu_eth,
	&boardinfo_modalix_zebu_mipi,
	&boardinfo_modalix_kontron,
	&boardinfo_modalix_kontron_16g,
};

static struct mm_region simaai_mem_map[] = {
	{
		/* OCM */
		.virt = 0x0UL,
		.phys = 0x0UL,
		.size = 0x800000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_NORMAL) |
			 PTE_BLOCK_INNER_SHARE
	}, {
		/* Memory mapped registers */
		.virt = 0x800000UL,
		.phys = 0x800000UL,
		.size = 0x1000000000UL - 0x800000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
	}, {
		/* DRAM */
		.virt = 0x1000000000UL,
		.phys = 0x1000000000UL,
		.size = 0x1000000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_NORMAL) |
			 PTE_BLOCK_INNER_SHARE
	}, {
		/* PCIe0 64-bit MEM: 0x4000000000 - 0x40EFFFFFFF */
		.virt = 0x4000000000UL,
		.phys = 0x4000000000UL,
		.size = 0x0F0000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
	}, {
		/* PCIe0 ECAM: 0x4FF0000000 - 0x4FFFFFFFFF */
		.virt = 0x4FF0000000UL,
		.phys = 0x4FF0000000UL,
		.size = 0x10000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
	}, {
		/* PCIe2 64-bit MEM: 0x6000000000 - 0x60EFFFFFFF */
		.virt = 0x6000000000UL,
		.phys = 0x6000000000UL,
		.size = 0x0F0000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
	}, {
		/* PCIe2 ECAM: 0x6FF0000000 - 0x6FFFFFFFFF */
		.virt = 0x6FF0000000UL,
		.phys = 0x6FF0000000UL,
		.size = 0x10000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
	}, {
		/* PCIe3 64-bit MEM: 0x7000000000 - 0x70EFFFFFFF */
		.virt = 0x7000000000UL,
		.phys = 0x7000000000UL,
		.size = 0x0F0000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
	}, {
		/* PCIe3 ECAM: 0x7FF0000000 - 0x7FFFFFFFFF */
		.virt = 0x7FF0000000UL,
		.phys = 0x7FF0000000UL,
		.size = 0x10000000UL,
		.attrs = PTE_BLOCK_MEMTYPE(MT_DEVICE_NGNRNE) |
			 PTE_BLOCK_NON_SHARE |
			 PTE_BLOCK_PXN | PTE_BLOCK_UXN
}, {

		/* List terminator */
		0,
}
};

struct mm_region *mem_map = simaai_mem_map;

static int print_ocm_info(void);

static boardinfo_t * get_board_info(void)
{
	int i;
	board_id_t id = get_board_id();

	for (i = 0; i < ARRAY_SIZE(boards); i++)
		if(id == boards[i]->id)
			return boards[i];

	return boards[0];
}

static inline unsigned int read_clusterctrl(void)
{
	unsigned int val;

	asm volatile("mrs %0, S3_0_C15_C3_4" : "=r" (val) : : "cc");
	return val;
}

static inline void write_clusterctrl(unsigned int val)
{
	asm volatile("msr S3_0_C15_C3_4, %0" : : "r" (val) : "cc");
	isb();
}

static int init_sio(void){
	board_id_t id = get_board_id();
	volatile uint32_t val = 0;

	if (IS_ZEBU(id)) {
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR) , uint32_t, 0xaa );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_RT_ADDR) , uint32_t, 0xff );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR) , uint32_t, 0x55 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_PDN_ADDR) , uint32_t, 0xaa );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_PUP_ADDR) , uint32_t, 0x00 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_STR_ADDR) , uint32_t, 0x10101010 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_RSTSET_ADDR) , uint32_t, (1 << 6) | (1 << 7) | (1 << 8) | (1 << 9) );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (6 << 2)) , uint32_t, 0x1 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (6 << 2)) , uint32_t, 0x80000001 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (7 << 2)) , uint32_t, 0x1 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (7 << 2)) , uint32_t, 0x80000001 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x1 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x80000001 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (9 << 2)) , uint32_t, 0x1 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (9 << 2)) , uint32_t, 0x80000001 );
		udelay(1);
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_RSTCLR_ADDR) , uint32_t, (1 << 6) | (1 << 7) | (1 << 8) | (1 << 9) );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR) , uint32_t, 0x0101 );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR) , uint32_t, 0x01010101 );
		modalix_writel( (SIO0_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_CTL_ADDR), uint32_t, 0xff );
		modalix_writel( (SIO0_AHB_START_ADDR + SIO_REG__SIO_SIRQ_ADDR), uint32_t, 0xba98 );
		return 0;
	}

	if ((id == MODALIX_SOM) || (id == MODALIX_SOM_MICRONFLASH) || (id == MODALIX_SOM_V2) || (id == MODALIX_SOM_8G) || (id == MODALIX_SOM_16G)
	     || (id == MODALIX_SOM_16G_NOHDMI) || (id == MODALIX_SOM_8G_X64) || (id == MODALIX_SOM_8G_HDMI)
	     || (id == MODALIX_SOM_16G_NOHDMI_NOUART1) || (id == MODALIX_SOM_8G_HDMI_NOUART1)
	     || (id == MODALIX_SOM_8G_X64_NOUART1) || (id == MODALIX_SOM_16G_NOUART1)) {
		val = *((volatile uint32_t *)(SIO1_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR));
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR) , uint32_t, 0x24 | val);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RT_ADDR) , uint32_t, 0x30);
		val = *((volatile uint32_t *)(SIO1_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR));
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR) , uint32_t, 0x14 | val);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_PDN_ADDR) , uint32_t, 0x20);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_PUP_ADDR) , uint32_t, 0x00);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_STR_ADDR) , uint32_t, 0x10f0000);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RSTSET_ADDR) , uint32_t, (1 << 8));
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x1);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x80000001);
		udelay(1);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RSTCLR_ADDR) , uint32_t, (1 << 8));
		val = *((volatile uint32_t *)(SIO1_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR));
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR) , uint32_t, 0x0101 | val);
		val = *((volatile uint32_t *)(SIO1_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR));
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR) , uint32_t, 0x01010200 | val);
		modalix_writel( (SIO1_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_CTL_ADDR), uint32_t, 0xf0);
		val = *((volatile uint32_t *)(SIO1_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_DR_ADDR));
		modalix_writel( (SIO1_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_DR_ADDR), uint32_t, 0x4 | val);
		val = *((volatile uint32_t *)(SIO1_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_DDR_ADDR));
		modalix_writel( (SIO1_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_DDR_ADDR), uint32_t, 0x4 | val);
		modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_SIRQ_ADDR), uint32_t, 0xba00);

		modalix_writel( (SIO6_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR) , uint32_t, 0xff);
		modalix_writel( (SIO6_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR) , uint32_t, 0xff);
		modalix_writel( (SIO6_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR) , uint32_t, 0x0101);
		modalix_writel( (SIO6_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR) , uint32_t, 0x02020202);
		modalix_writel( (SIO6_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_DDR_ADDR), uint32_t, 0x1);

		/* SIO[2] I2C3 - LM96163 fan sensor */
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR) , uint32_t, 0xc0);
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR) , uint32_t, 0xc0);
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_RSTSET_ADDR) , uint32_t, (1 << 5));
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (5 << 2)) , uint32_t, 0x0a);
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (5 << 2)) , uint32_t, 0x0a | SIMAAI_SIODIV_EN);
		udelay(1);
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_RSTCLR_ADDR) , uint32_t, (1 << 5));
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR) , uint32_t, 0x0100);
		modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR) , uint32_t, 0x00000000);
		modalix_writel( (SIO2_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_CTL_ADDR), uint32_t, 0xc0);

		return 0;
	}

	/* SIO[1] UART2 - APU console 115200 */
	/* SIO[1] UART3 - CVU console 115200 */
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR) , uint32_t, 0xa0);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RT_ADDR) , uint32_t, 0xf0);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR) , uint32_t, 0x50);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_PDN_ADDR) , uint32_t, 0xa0);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_PUP_ADDR) , uint32_t, 0x00);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_STR_ADDR) , uint32_t, 0x1010000);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RSTSET_ADDR) , uint32_t, (1 << 8) | (1 << 9));
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x1);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x80000001);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (9 << 2)) , uint32_t, 0x1);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (9 << 2)) , uint32_t, 0x80000001);
	udelay(1);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RSTCLR_ADDR) , uint32_t, (1 << 8) | (1 << 9));
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR) , uint32_t, 0x0100);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR) , uint32_t, 0x01010000);
	modalix_writel( (SIO1_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_CTL_ADDR), uint32_t, 0xf0);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_SIRQ_ADDR), uint32_t, 0xba00);

   	if (id == MODALIX_HHHL || id == MODALIX_HHHL_X16 || id == MODALIX_KONTRON ||
                id == MODALIX_KONTRON_16G ||
                id == MODALIX_HHHL_V2_1R_WNB || id == MODALIX_HHHL_8G)
                return 0;

	/* SIO[2] UART2 - M4  console 115200 */
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_OE_ADDR) , uint32_t, 0x20);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_RT_ADDR) , uint32_t, 0x30);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_IE_ADDR) , uint32_t, 0x10);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_PDN_ADDR) , uint32_t, 0x20);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_PUP_ADDR) , uint32_t, 0x00);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_STR_ADDR) , uint32_t, 0x0010000);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_RSTSET_ADDR) , uint32_t, (1 << 8));
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x87);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (8 << 2)) , uint32_t, 0x80000087);
	udelay(1);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_RSTCLR_ADDR) , uint32_t, (1 << 8));
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_MX1_ADDR) , uint32_t, 0x0100);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_MX2_ADDR) , uint32_t, 0x00010000);
	modalix_writel( (SIO2_AHB_START_ADDR + 0x1000 + GPIO_REG__GPIO_SWPORTA_CTL_ADDR), uint32_t, 0x30);
	modalix_writel( (SIO2_AHB_START_ADDR + SIO_REG__SIO_SIRQ_ADDR), uint32_t, 0x0a00);

	return 0;
}

#ifdef CONFIG_DEBUG_UART_BOARD_INIT
void board_debug_uart_init(void)
{
	init_sio();
}
#endif

int arch_cpu_init(void)
{
	/*
	 * Disable sending of Cache Clean Evict. CLUSTERCTRL is an EL3 register:
	 * as BL33 under BL31 (EL2, every flavour) the access traps and BL31
	 * panics, and BL31 has already set the bit itself. Only a U-Boot
	 * entered at EL3 with no BL31 below it does this here. Keyed on the
	 * exception level, not tRoot's secure flag, so it holds for both.
	 */
	if (current_el() == 3) {
		u32 val = read_clusterctrl();
		val |= 1 << 3;
		write_clusterctrl(val);
	}
#ifdef CONFIG_DEBUG_UART
	/*
	 * The no-uart1 SoM repurposes the APU console UART as a device
	 * UART: no boot stage may transmit on it.  Skip the debug console
	 * but keep the SIO pinmux it would have set up.
	 */
	if (IS_NOUART1_SOM(get_board_id()))
		init_sio();
	else
		debug_uart_init();
#endif

	return 0;
}

/*
 * Force the DM console silent on the no-uart1 SoM.  Disabling the uart
 * nodes in the control dts is not enough: the console device is already
 * bound before the multi-dtb FIT selects the variant, so it keeps
 * printing.  This hook, honoured by console_update_silent(), sets
 * GD_FLG_SILENT from console_init_f() onward (needs CONFIG_SILENT_CONSOLE),
 * suppressing the banner and every later message on the repurposed UART.
 */
int board_silent(void)
{
	return IS_NOUART1_SOM(get_board_id());
}

void init_uart12_clk_div(void)
{
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RSTSET_ADDR) , uint32_t, (1 << UART2_DIV_INDEX));
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (UART2_DIV_INDEX << 2)) , uint32_t, UART2_DIV_VALUE);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_DIV__REGISTER_ARRAY_ADDR + (UART2_DIV_INDEX << 2)) , uint32_t, UART2_DIV_VALUE | SIMAAI_SIODIV_EN);
	udelay(1);
	modalix_writel( (SIO1_AHB_START_ADDR + SIO_REG__SIO_RSTCLR_ADDR) , uint32_t, (1 << UART2_DIV_INDEX));
}

int board_init(void)
{
	board_id_t id = get_board_id();

	/* SOM and HHHL X16 board has 28Gig with ECC enabled */
	if ((id == MODALIX_KONTRON) || (id == MODALIX_SOM) || (id == MODALIX_SOM_MICRONFLASH) || (id == MODALIX_HHHL_X16) ||
			(id == MODALIX_SOM_V2))
		mem_map[2].size = 0x700000000UL;

	if (IS_ZEBU(id))
		mem_map[2].size = 0x200000000UL;

	if ((id == MODALIX_SOM_8G) || (id == MODALIX_SOM_8G_X64) || (id == MODALIX_SOM_8G_HDMI) ||  (id == MODALIX_HHHL_8G) ||
	   (id == MODALIX_SOM_8G_HDMI_NOUART1) || (id == MODALIX_SOM_8G_X64_NOUART1))
		mem_map[2].size = 0x1c0000000UL;

	/* 16Gig boards give 14Gig usable with ECC enabled */
        if ((id == MODALIX_SOM_16G) || (id == MODALIX_SOM_16G_NOHDMI) ||
           (id == MODALIX_SOM_16G_NOHDMI_NOUART1) || (id == MODALIX_SOM_16G_NOUART1) ||
           (id == MODALIX_KONTRON_16G))
                mem_map[2].size = 0x380000000UL;

#ifndef CONFIG_DEBUG_UART
	if ((id == MODALIX_SOM) || (id == MODALIX_SOM_MICRONFLASH) || (id == MODALIX_SOM_V2) || (id == MODALIX_SOM_8G) ||
	   (id == MODALIX_SOM_16G) || (id == MODALIX_SOM_16G_NOHDMI) || (id == MODALIX_SOM_8G_X64) || (id == MODALIX_SOM_8G_HDMI) ||
	   (id == MODALIX_SOM_16G_NOHDMI_NOUART1) || (id == MODALIX_SOM_8G_HDMI_NOUART1) ||
	   (id == MODALIX_SOM_8G_X64_NOUART1) || (id == MODALIX_SOM_16G_NOUART1))
		init_uart12_clk_div();
#endif

	return 0;
}

void sima_set_dtb_name(void)
{
	boardinfo_t *info = get_board_info();

	env_set("fdt_name", info->linuxdtb);
}

void print_simaai_banner(void)
{
	char buf[255] = {0};
	int len = 0;
	char *corp = " * SiMa Technologies, Inc. * \n";
	int i = 0;

	len += sprintf(&buf[len], "%s\n", corp);
	len += sprintf(&buf[len], "%s\n", version_string);

	puts("\n");

	for (int i = 0; i < 30; i++)
		puts("*");

	puts("\n");
	puts(buf);

	for (int i = 0; i < 30; i++)
		puts("*");

	puts("\n");
	puts("\n");
}

#ifdef CONFIG_BOARD_LATE_INIT

#define MODALIX_APU_CORES               8
#define MODALIX_APU_FREQ_MHZ            1400
#define MODALIX_EVU_CORES               4
#define MODALIX_EVU_FREQ_MHZ            1000
#define MODALIX_ISP_FREQ_MHZ            1200
#define MODALIX_QSPI_SIZE_MB            64
#define MODALIX_DRAM_BUS_WIDTH_BITS     128
#define MODALIX_MLA_TOPS                50

static uint32_t modalix_ddr_chip_width(ddr_type_t type)
{
	switch (type) {
	case PHY_DDR_1600_X16_2R_16Gb:
	case PHY_DDR_3200_X16_2R_16Gb:
	case PHY_DDR_3200_X16_1R_16Gb:
	case PHY_DDR_3200_X16_1R_8Gb:
	case PHY_DDR_3200_X16_1R_16Gb_8GB:
		return 16;
	case PHY_DDR_1600_X8_2R_16Gb:
	case PHY_DDR_3200_X8_2R_16Gb:
		return 8;
	default:
		return 0;
	}
}

static void print_soc_ip_details(void)
{
	ddrc_settings_t *ddr = get_ddrc_settings();
	uint64_t dram_size = mem_map[2].size;
	uint32_t ddr_mhz = ddr ? freq_to_uint(ddr->type) : 0;
	uint32_t ddr_mbps = ddr_mhz * 2;  /* DDR = double data rate */
	uint32_t chip_width = ddr ? modalix_ddr_chip_width(ddr->type) : 0;
	uint32_t mla_mhz = get_mla_freq();

	printf("SoC IP details:\n");
	printf("\tAPU : ARM Cortex-A65, %u cores @ %u.%u GHz\n",
	       MODALIX_APU_CORES,
	       MODALIX_APU_FREQ_MHZ / 1000, (MODALIX_APU_FREQ_MHZ / 100) % 10);
	printf("\tEVU : EV74, %u cores @ %u.%u GHz\n",
	       MODALIX_EVU_CORES,
	       MODALIX_EVU_FREQ_MHZ / 1000, (MODALIX_EVU_FREQ_MHZ / 100) % 10);
	printf("\tISP : ARM C71 @ %u.%u GHz\n",
	       MODALIX_ISP_FREQ_MHZ / 1000, (MODALIX_ISP_FREQ_MHZ / 100) % 10);
	printf("\tQSPI: %u MB\n", MODALIX_QSPI_SIZE_MB);
	printf("\tDRAM: LPDDR5 %llu GiB, %u-bit @ %u Mbps (chip x%u)\n",
	       (unsigned long long)(dram_size >> 30),
	       MODALIX_DRAM_BUS_WIDTH_BITS, ddr_mbps, chip_width);
	printf("\tMLA : %u TOPS %u.%u GHz\n",
	       MODALIX_MLA_TOPS,
	       mla_mhz / 1000, (mla_mhz / 100) % 10);
}

#if IS_ENABLED(CONFIG_DM_I2C)
int modalix_lm96163_fan_init(void);
#endif

/*
 * The no-uart1 SoM has no console: board "UART1" (the APU console UART,
 * Linux ttyS0) is repurposed as a device UART, so the kernel must not
 * claim it as console.  bootargs_common comes from the default env or a
 * shipped uboot.env, both of which carry "console=ttyS0,..." — strip any
 * console= token before the fix_rootfs_* helpers compose bootargs.
 */
static void modalix_strip_console_bootarg(void)
{
	const char *src = env_get("bootargs_common");
	char buf[512];
	char *dst = buf;

	if (!src || strlen(src) >= sizeof(buf))
		return;

	while (*src) {
		const char *end = strchr(src, ' ');

		if (!end)
			end = src + strlen(src);
		if (strncmp(src, "console=", 8)) {
			memcpy(dst, src, end - src);
			dst += end - src;
			*dst++ = ' ';
		}
		src = (*end == ' ') ? end + 1 : end;
	}
	while (dst > buf && dst[-1] == ' ')
		dst--;
	*dst = '\0';
	env_set("bootargs_common", buf);
}

/*
 * The MMC device U-Boot itself came from, which tRoot publishes in uboot_src
 * at every load site including the fallbacks. Everything belonging to the
 * booted image - its environment, its dm-table - follows this. Board state
 * does not; see ddr_tuning_devpart(), which stays on the eMMC deliberately.
 */
static int sima_boot_mmc_dev(void)
{
	return (shmem_get_uboot_src() == SIMA_UBOOT_SRC_SDCARD) ? 1 : 0;
}

/*
 * The U-Boot environment is a file (uboot.env) on the A/B boot partition the
 * board booted from, so env reads and saveenv both target the active slot -
 * the one runtime write the otherwise read-only boot partition allows, and a
 * development convenience rather than a production path. Falls back to slot
 * A's partition when tRoot named no slot (older tRoot, or a boot that did
 * not come from an A/B boot partition), matching the distro scan fallback.
 *
 * The device is the medium that image booted from, not always the eMMC.
 */
char *env_fat_get_dev_part(void)
{
	static char buf[8];
	int part = (shmem_emmc_boot_slot() == 1) ? 2 : 1;

	snprintf(buf, sizeof(buf), "%d:%d", sima_boot_mmc_dev(), part);

	return buf;
}

/*
 * Publish the A/B boot partition tRoot loaded this u-boot.bin from, for the
 * distro boot scan to use in place of scanning for a bootable flag.
 *
 * bootslot_id is the scan's own name for that device, "${devtype}${devnum}"
 * as the scan sees it, and it names the medium U-Boot came from: the scan is
 * shared with USB, the peer MMC and NVMe, which are walked first and have no
 * reason to inherit the boot device's partition numbering. Spelling it as the
 * eMMC left an SD boot matching nothing, so the override was dropped silently
 * and the scan fell back to partition 1 -- slot A -- whichever slot tRoot had
 * actually used.
 *
 * bootslot_part is the partition number, not the slot number, because that is
 * what the scan consumes: it feeds devplist, which distro_bootpart is drawn
 * from, and every load in the boot script is relative to that. The boot file
 * systems are the first two partitions in slot order and U-Boot numbers
 * partitions from one, so slot A is 1 and slot B is 2.
 *
 * Left unset when tRoot said nothing, which is deliberate and is what keeps
 * this compatible both ways: the scan falls back to the bootable flag and then
 * to partition 1 exactly as before, so a board pairing this U-Boot with an
 * older tRoot -- or booting from something that is not an A/B boot slot at all
 * -- behaves as it did. Only an explicit slot changes anything.
 */
static void sima_set_boot_slot_part(void)
{
	int slot = shmem_emmc_boot_slot();
	char id[8];

	if (slot < 0) {
		env_set("bootslot_id", NULL);
		env_set("bootslot_part", NULL);
		return;
	}

	snprintf(id, sizeof(id), "mmc%d", sima_boot_mmc_dev());

	/* Both halves, because the scan matches on the pair: clearing either one
	 * disables the override rather than half-applying it. */
	env_set("bootslot_id", id);
	env_set_ulong("bootslot_part", (unsigned long)slot + 1);
	printf("tRoot booted %s slot %c, boot partition %d\n",
	       sima_boot_mmc_dev() ? "SD" : "eMMC",
	       (slot == 1) ? 'B' : 'A', slot + 1);
}

static void sima_set_boot_count(void)
{
	int count = shmem_boot_count();

	/* Cleared when tRoot published none, so a value left in the environment
	 * by an earlier boot cannot be read as this boot's. */
	if (count < 0) {
		env_set("troot_bootcount", NULL);
		return;
	}

	env_set_ulong("troot_bootcount", (unsigned long)count);
	printf("tRoot boot-attempt count %d\n", count);
}

#define SIMA_ROOTFS_BLKMAP	"rootfs"

static int sima_dm_table_get(const char *table, const char *key, ulong *val)
{
	size_t len = strlen(key);
	const char *p = table;

	while (p) {
		if (!strncmp(p, key, len) && p[len] == '=') {
			*val = dectoul(p + len + 1, NULL);
			return 0;
		}
		p = strchr(p, '\n');
		if (p)
			p++;
	}

	return -ENOENT;
}

/*
 * The 88x3310 has no non-volatile memory for its firmware, so after a cold
 * power-on mv3310_load_fw() downloads /lib/firmware/x33x0fw.hdr through
 * the fs-loader (storage_interface/fw_dev_part). The file is in the
 * rootfs, a logical volume U-Boot cannot open as a partition.
 * dm-table.env on the boot partition tRoot booted records where that
 * slot's volume sits in the LVM partition, the same table the kernel maps
 * root with, so expose that range as a blkmap device and point the
 * fs-loader at it.
 */

static void sima_fw_loader_map_rootfs(void)
{
	struct disk_partition lvm;
	struct blk_desc *boot, *bd;
	struct udevice *dev;
	char table[512], devnum[8];
	const char *iface;
	ulong dmoff, dmlen;
	loff_t len;
	int ret;

	/*
	 * User override takes precedence. fw_dev_part without
	 * storage_interface assume as mmc partition. Any interface other than
	 * blkmap is left as is. A saved blkmap value is stale, so map again.
	 */
	iface = env_get("storage_interface");
	if (!iface && env_get("fw_dev_part")) {
		env_set("storage_interface", "mmc");
		return;
	}

	if (iface && strcmp(iface, "blkmap"))
		return;

	env_set("fw_dev_part", NULL);

	/* Only boards whose PHY needs firmware declare a loader */
	if (!ofnode_valid(ofnode_by_compatible(ofnode_null(), "u-boot,fs-loader")))
		return;

	boot = blk_get_dev("mmc", sima_boot_mmc_dev());
	if (!boot)
		return;

	/* The boot partition env_fat_get_dev_part() also uses: same medium and
	 * same slot, so the firmware comes out of the image that booted. */
	if (fs_set_blk_dev_with_part(boot, shmem_emmc_boot_slot() == 1 ? 2 : 1))
		return;

	if (fs_read("/dm-table.env", map_to_sysmem(table), 0,
		    sizeof(table) - 1, &len))
		return;
	table[len] = '\0';

	if (sima_dm_table_get(table, "dmoff", &dmoff) ||
	    sima_dm_table_get(table, "dmlen", &dmlen) ||
	    part_get_info(boot, env_get_ulong("lvm_partid", 10, 3), &lvm))
		return;

	ret = blkmap_create(SIMA_ROOTFS_BLKMAP, &dev);
	if (ret)
		goto err;

	ret = blkmap_map_linear(dev, 0, dmlen, boot->bdev, lvm.start + dmoff);
	if (ret) {
		blkmap_destroy(dev);
		goto err;
	}

	bd = dev_get_uclass_plat(((struct blkmap *)dev_get_plat(dev))->blk);
	snprintf(devnum, sizeof(devnum), "%d", bd->devnum);
	env_set("storage_interface", "blkmap");
	env_set("fw_dev_part", devnum);
	return;

err:
	printf("88x3310 firmware: cannot map rootfs: %d\n", ret);
}

/*
 * Standalone build only supports non-secure. It ships no kernel-FIT
 * public key and no signing keys, so a build from it enforces no FIT
 * signature: required = "conf" is not in effect and FIT images are checked
 * by hash only. Do not assume otherwise. (sima-uboot-fitkey.sh can embed a
 * key into the control DTBs, but nothing in this repository invokes it.)
 *
 * For a build that does carry a key, on a non-secure boot (tRoot's secure
 * flag is 0) relax it to hash-only: rewrite every key's "required" to "none"
 * in the relocated control DTB, so fit_config_verify_required_keys() has
 * nothing to enforce, while bootm still checks each image's hash ("verify"
 * stays on). The value is rewritten in place at the same length, so no node
 * offsets move. Anything other than exactly 0 keeps the key enforced.
 */
static void modalix_fit_relax_required_keys(void)
{
	void *blob = (void *)gd->fdt_blob;
	int sig_node, key_node, len;
	const char *required;

	sig_node = fdt_subnode_offset(blob, 0, FIT_SIG_NODENAME);
	if (sig_node < 0)
		return;

	fdt_for_each_subnode(key_node, blob, sig_node) {
		required = fdt_getprop(blob, key_node, FIT_KEY_REQUIRED, &len);
		if (!required || len != sizeof("conf") || strcmp(required, "conf"))
			continue;
		if (fdt_setprop_inplace(blob, key_node, FIT_KEY_REQUIRED,
					"none", sizeof("none")))
			printf("FIT: could not relax key '%s'\n",
			       fdt_get_name(blob, key_node, NULL));
		else
			printf("FIT: non-secure boot, key '%s' not required (hashes still verified)\n",
			       fdt_get_name(blob, key_node, NULL));
	}
}

int board_late_init(void)
{
	uint32_t altboot;
	unsigned long bootlimit;
	int32_t res = 0, i;
	unsigned char mac[6];
	boardinfo_t *info = get_board_info();
	char bootcmd_str[40];
	uint16_t secure_boot = 0;

	printf("MLA Frequency: %dMHz\n", get_mla_freq());

	if (IS_ZEBU(info->id)) {
		env_set("bootdelay", "0");
		sprintf(bootcmd_str, "booti %s - %s",
			env_get("kernel_addr"), env_get("fdt_addr"));
		env_set("bootcmd", bootcmd_str);
	}

	if (info->id != MODALIX_VDK && info->id != MODALIX_ZEBU &&
	    info->id != MODALIX_ZEBU_BASIC && info->id != MODALIX_ZEBU_PCIE &&
	    info->id != MODALIX_ZEBU_MIPI)
		sima_eth_init();

	res = populate_mac(mac);
	for(i = 0; i < 4; i++) {
		if(res == 0)
			eth_env_set_enetaddr_by_index("eth", i, mac);
		eth_env_get_enetaddr_by_index("eth", i, mac);
		mac[5]++;
	}

	sima_fw_loader_map_rootfs();

	secure_boot = get_secure_boot_status();
	/*
	 * BL31 runs on every flavour, so its PSCI node and the BL31/OP-TEE
	 * reservations apply to every boot: the memory map is the same whether
	 * or not OP-TEE was started. ft_board_setup() drops /firmware/optee
	 * again on a non-secure boot.
	 */
	env_set("secure_boot_dtbo", "secure-boot.dtbo");
	env_set("secure_boot_mode", secure_boot ? "1" : NULL);
	if (!secure_boot)
		modalix_fit_relax_required_keys();

	sima_set_dtb_name();

	if (IS_NOUART1_SOM(info->id)) {
		modalix_strip_console_bootarg();
		/*
		 * The repurposed console UART is silenced for OUTPUT only
		 * (board_silent(): the console device binds before the
		 * multi-dtb FIT selects the variant, so the dts disable
		 * cannot help) - its INPUT still feeds autoboot's abort
		 * check. Customer traffic on the device UART during the
		 * bootdelay window then aborts into a prompt that is both
		 * invisible and unusable on a silent console.
		 * bootdelay=-2 boots unconditionally: no delay, no abort
		 * check. Set every boot; a prompt is unreachable on this
		 * board by design, so nothing is lost.
		 *
		 * -2 skips only abortboot(); bootcmd execution remains
		 * interruptible: the hush parser polls ctrlc() on every
		 * loop iteration and one 0x03 byte from the device UART
		 * is sticky for the rest of the scripted boot (only
		 * interactive input clears it). That single byte can
		 * abort the distro scan into the deliberate wdt-stop
		 * tail (a counted A/B boot attempt) or silently skip
		 * the dtbo loop, secure-boot.dtbo included. Turn Ctrl-C
		 * handling off for good: autoboot_command() only does
		 * this itself when AUTOBOOT_KEYED is set, and nothing
		 * on the boot path switches it back on.
		 */
		env_set("bootdelay", "-2");
		disable_ctrlc(1);
	}

	shmem_ocm_set_uboot_run_mode(1);
	sima_set_boot_slot_part();
	sima_set_boot_count();
	altboot = get_boot_partitions_mode();
	if (altboot == 0x1) {
		printf("altbootmode is set in ocm shm, altboot:0x%x \n",altboot);
		if ( env_get_ulong("upgrade_available", 10, 0)) {
			bootlimit = env_get_ulong("bootlimit", 10, 0);
			/* set bootcount > bootlimit so that u-boot triggers altbootcmd to boot from secondary partitions */
			env_set_ulong("bootcount", bootlimit + 1);
			printf("set to boot from altboot \n");
		}
	}

    print_simaai_banner();
    print_ocm_info();
    print_soc_ip_details();

	if (!sima_ddr_quickboot_active())
		sima_ddr_save_pending_tuning();

#if IS_ENABLED(CONFIG_DM_I2C)
	/*
	 * On SoM boards, program the LM96163 autonomous fan LUT now so the
	 * board fan is controlled from boot onward (and preserved across the
	 * kernel handoff). Best-effort: a failure must not block boot.
	 */
	if (info->id == MODALIX_SOM || info->id == MODALIX_SOM_MICRONFLASH ||
	    info->id == MODALIX_SOM_V2 || info->id == MODALIX_SOM_8G ||
	    info->id == MODALIX_SOM_8G_X64 || info->id == MODALIX_SOM_8G_HDMI ||
	    info->id == MODALIX_SOM_16G || info->id == MODALIX_SOM_16G_NOHDMI ||
	    info->id == MODALIX_SOM_16G_NOHDMI_NOUART1 ||
	    info->id == MODALIX_SOM_8G_HDMI_NOUART1 ||
	    info->id == MODALIX_SOM_8G_X64_NOUART1 ||
	    info->id == MODALIX_SOM_16G_NOUART1)
		modalix_lm96163_fan_init();
#endif

	return 0;
}
#endif

#ifdef CONFIG_OF_BOARD_SETUP
int ft_board_setup(void *blob, struct bd_info *bd)
{
	int  nodeoffset, res, i, len;
	const char ocm_path[] = "/reserved-memory/ocm@0";
	const char pcieocm_path[] = "/reserved-memory/ocm@600000";
	const char pcieep_path[] = "/pcie0@0x6000000";
	const char dmscma_path[] = "/reserved-memory/dms@0x1400000000";
	const char xgmac_path[4][20] = {
					"/ethernet@a800000",
					"/ethernet@b800000",
					"/ethernet@c800000",
					"/ethernet@d800000"
					};
	const char propname[] = "local-mac-address";

	const fdt64_t new_ocm[] = { cpu_to_fdt64(0x0), cpu_to_fdt64(0x800000) };
	const fdt64_t new_pcie[] = { cpu_to_fdt64(0x800000), cpu_to_fdt64(0x0) };
	fdt64_t *new_dmscma;
	char *ep = NULL;
	uint64_t dmscma_size = SZ_1G;
	unsigned char mac[ARP_HLEN];

	/*
	 * Publish the efuse board ID to Linux: nothing on the running system
	 * can read the efuse, and the update engine needs the ID to check a
	 * bundle's hardware compatibility (userspace derives /etc/hwrevision
	 * from this property). tRoot and U-Boot both already know the ID;
	 * this is just the last hop.
	 */
	nodeoffset = fdt_path_offset(blob, "/chosen");
	if (nodeoffset >= 0) {
		res = fdt_setprop_u32(blob, nodeoffset, "simaai,board-id",
				      get_board_id());
		if (res < 0)
			printf("Cannot set /chosen simaai,board-id: %s\n",
			       fdt_strerror(res));
	}

	/*
	 * secure-boot.dtbo is applied on every boot (board_late_init) so the
	 * memory map is the same everywhere, but OP-TEE only runs on a secure
	 * boot: elsewhere BL2 skipped it, and a /firmware/optee node would have
	 * the kernel probe a TEE that is not there. Done before the early
	 * returns below.
	 */
	if (!get_secure_boot_status()) {
		nodeoffset = fdt_path_offset(blob, "/firmware/optee");
		if (nodeoffset >= 0) {
			res = fdt_del_node(blob, nodeoffset);
			if (res < 0)
				printf("Cannot remove /firmware/optee: %s\n",
				       fdt_strerror(res));
		}
	}

	/* update mac addresses */
	for (i=0; i < 4; i++) {
		if (eth_env_get_enetaddr_by_index("eth", i, mac)) {
			nodeoffset = fdt_path_offset(blob, xgmac_path[i]);
			if (nodeoffset < 0) {
				printf("Cannot find path %s in dtb: %s\n", xgmac_path[i], fdt_strerror(nodeoffset));
				continue;
			}

			if (fdt_get_property(blob, nodeoffset, propname, NULL)) {
				res = fdt_setprop(blob, nodeoffset, propname, (void *)mac, sizeof(mac));
				if (res)
					printf("failed to set mac address err=%s\n", fdt_strerror(res));
			}
		}
	}

	if(get_pcie_enabled())
		printf("PCIe enabled, leaving OCM memory node unchanged\n");
	else {

		/* Disable PCIe EP driver */
		nodeoffset = fdt_path_offset(blob, pcieep_path);
		if (nodeoffset < 0) {
			printf("Cannot find path %s in dtb: %s\n", pcieep_path, fdt_strerror(nodeoffset));
			return 0;
		}

		res = fdt_setprop_string(blob, nodeoffset, "status", "disabled");
		if (res < 0)
			printf("Cannot disable node %s in dtb\n", pcieep_path);
		else
			printf ("Disabled node %s in dtb\n", pcieep_path);

		/* Increase size of generic OCM */
		nodeoffset = fdt_path_offset(blob, ocm_path);
		if (nodeoffset < 0) {
			printf("Cannot find path %s in dtb: %s\n", ocm_path, fdt_strerror(nodeoffset));
			return 0;
		}

		res = fdt_setprop(blob, nodeoffset, "reg", new_ocm, sizeof(new_ocm));
		if (res < 0)
			printf("Cannot updates size of %s to 0x%08lx in dtb: %s\n", ocm_path, fdt64_to_cpu(new_ocm[1]), fdt_strerror(res));
		else
			printf ("Updated size of %s to 0x%08lx bytes in dtb\n", ocm_path, fdt64_to_cpu(new_ocm[1]));

		/* Decrease size of PCIe OCM */
		nodeoffset = fdt_path_offset(blob, pcieocm_path);
		if (nodeoffset < 0) {
			printf("Cannot find path %s in dtb: %s\n", pcieocm_path, fdt_strerror(nodeoffset));
			return 0;
		}

		res = fdt_setprop(blob, nodeoffset, "reg", new_pcie, sizeof(new_pcie));
		if (res < 0)
			printf("Cannot updates size of %s to 0x%08lx in dtb: %s\n", pcieocm_path, fdt64_to_cpu(new_pcie[1]), fdt_strerror(res));
		else
			printf ("Updated size of %s to 0x%08lx bytes in dtb\n", pcieocm_path, fdt64_to_cpu(new_pcie[1]));
	}

	ep = env_get("dms_cma_size");
	if(ep != NULL) {
		dmscma_size = (uint64_t)simple_strtoul(ep, NULL, 10);
		if(dmscma_size < SZ_1G) {
			printf("Cannot set DMS CMA size to less than 1 GB, using 1 GB instead\n");
			dmscma_size = SZ_1G;
		}
		if(dmscma_size > (48ULL * SZ_1G)) {
			printf("Cannot set DMS CMA size to more than 48 GB, using 48 GB instead\n");
			dmscma_size = (48ULL * SZ_1G);
		}

		nodeoffset = fdt_path_offset(blob, dmscma_path);
		if (nodeoffset < 0) {
			printf("Cannot find path %s in dtb: %s\n", dmscma_path, fdt_strerror(nodeoffset));
			return 0;
		}
		new_dmscma = fdt_getprop(blob, nodeoffset, "reg", &len);
		if (!new_dmscma || (len != (sizeof(*new_dmscma) * 2))) {
			printf("Cannot get reg of %s in dtb: %s\n", dmscma_path, fdt_strerror(res));
			return 0;
		}

		new_dmscma[1] = cpu_to_fdt64(dmscma_size);
		res = fdt_setprop(blob, nodeoffset, "reg", new_dmscma, sizeof(*new_dmscma) * 2);
		if (res < 0)
			printf("Cannot updates size of %s in dtb: %s\n", dmscma_path, fdt_strerror(res));
		else
			printf ("Updated size of %s to 0x%08lx bytes in dtb\n", dmscma_path, dmscma_size);
	}
	return 0;
}
#endif

int dram_init(void)
{
	int ret;
	uint16_t ddr_init_done = 0;

	ret = fdtdec_setup_mem_size_base();
	if (ret)
		return ret;

	ddr_init_done = shmem_ddr_init_done();

	if (!ddr_init_done)
		sima_ddr_init();
	else
		printf("DDR Already Initialized Skipping here..\n");

#ifdef CONFIG_CMD_DDR
	cli_init();
	cli_loop();
#endif

#ifdef CPU_RELEASE_ADDR
	*(unsigned long *)CPU_RELEASE_ADDR = 0;
#endif

	return 0;
}

ddrc_settings_t * get_ddrc_settings(void)
{
	boardinfo_t *info = get_board_info();

	return info->ddr;
}

#ifdef CONFIG_MULTI_DTB_FIT
int board_fit_config_name_match(const char *name)
{
	boardinfo_t *info = get_board_info();

	if (!strcmp(name, info->ubootdtb))
		return 0;

	return -1;
}
#endif

#define PCIE_APB_START_ADDR 0x0005e00000ULL
#define PCIE_SYS_REG__PCIE0_LINK_DBG_2_ADDR 0x001000b4

static void get_pcie_reg_info(void)
{
  board_id_t id = get_board_id();
  printf("\tPCIE0_LINK_DBG_2: 0x%x\n",
         *((u32 *)(PCIE_APB_START_ADDR + PCIE_SYS_REG__PCIE0_LINK_DBG_2_ADDR)));

  if (!IS_ZEBU(id))
    printf("\tIOMUX_REG_0: 0x%x\n",
           *((u32 *)(PCIE_APB_START_ADDR + PRC_REG__IOMUX_REG__IOMUX_REG_0_ADDR)));
}

static const char *uboot_src_str(uint8_t src)
{
  /* Mapping matches tRoot's u_boot_src encoding. */
  static const char * const names[] = {
    [0] = "emmc",
    [1] = "sdcard",
    [2] = "spi flash",
  };
  if (src < ARRAY_SIZE(names) && names[src])
    return names[src];
  return "unknown";
}

static int print_ocm_info(void) {
  boardinfo_t *info = get_board_info();
  uint32_t pcieEn = get_pcie_enabled();
  int bootcnt = shmem_boot_count();

  printf("Board: %s\n", info->name);
  printf("Board-id: 0x%x\n", info->id);
  printf("Secure-boot: %d\n", get_secure_boot_status());
  printf("Alt-boot: %d\n", get_boot_partitions_mode());
  printf("Boot-attempt count: %d\n", bootcnt);
  printf("pcie-enabled: %d\n", pcieEn);
  printf("u-boot src: %s\n", uboot_src_str(shmem_get_uboot_src()));
  printf("U-boot device tree name: %s.dtb\n", info->ubootdtb);
  printf("Linux device tree name: %s\n", info->linuxdtb);

  if (pcieEn) {
    printf("PCIe Reg info\n");
    get_pcie_reg_info();
  }

  return 0;
}
