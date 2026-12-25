/* Host test for the MDIO access of the Ethernet driver (ra305x_drivers/eth_ra305x/if_ra305x.c):
 * the wait has a limit, and an access that failed is neither written back nor taken for a port
 * without link. The controller and the PHYs are simulated. tools/test_wifi_ui.py cuts the
 * functions of the driver into mdio_parts.h. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef unsigned int cyg_uint32;
typedef unsigned int cyg_handle_t;
typedef unsigned long cyg_addrword_t;

#define CONFIG_MT7628_ASIC
#define BIT(n) (1u << (n))
#define RAESW_PHY_CTRL0_REG		0x00C0
#define RAESW_PHY_CTRL1_REG		0x00C4
#define RAESW_PORT_ABILITY_REG		0x0080
#define RAESW_PHY_LINK_SHIFT		25
#define RAESW_PHY_MII_WRITE		BIT(13)
#define RAESW_PHY_MII_READ		BIT(14)
#define RAESW_PHY_MII_REGNUM_SHIFT	8
#define RAESW_PHY_MII_DATA_SHIFT	16
#define RAESW_PHY_MII_WRITEOK		BIT(0)
#define RAESW_PHY_MII_READOK		BIT(1)
#define PHY_CONTROL_REG			0
#define PHY_STATUS_REG			1
#define PHY_AUTONEG_ADVERT		4
#define PHY_AUTONEG_REMOTE		5
#define PHY_CONTROL_AUTONEG_EN		BIT(12)
#define PHY_CONTROL_POWERDOWN		BIT(11)
#define PHY_CONTROL_AUTONEG_RST		BIT(9)
#define PHY_STATUS_LINK_OK		BIT(2)
#define PHY_AUTONEG_10BASET_HDX		BIT(5)
#define PHY_AUTONEG_10BASET_FDX		BIT(6)
#define PHY_AUTONEG_100BASETX_HDX	BIT(7)
#define PHY_AUTONEG_100BASETX_FDX	BIT(8)
#define PHY_AUTONEG_CAP_MASK		(PHY_AUTONEG_10BASET_HDX | PHY_AUTONEG_10BASET_FDX | \
					 PHY_AUTONEG_100BASETX_HDX | PHY_AUTONEG_100BASETX_FDX)

/* the PHYs; a bit set in no_read/no_write: that register of every PHY never answers */
static unsigned int phy[5][32];
static unsigned int no_read, no_write, writes[32], link_mask;
static int irq_off, delays, delays_max, lines;
static int latency;			/* polls before the next access ends */
static cyg_uint32 ctrl0, ctrl1, flags, ability;

/* "done" of CTRL1 is cleared by the read that returns it */
static cyg_uint32 *fake_reg(int reg)
{
	if (reg == RAESW_PHY_CTRL0_REG)
		return &ctrl0;
	if (reg == RAESW_PORT_ABILITY_REG) {
		ability = link_mask << RAESW_PHY_LINK_SHIFT;
		return &ability;
	}
	assert(reg == RAESW_PHY_CTRL1_REG);
	if (ctrl0 && latency)
		latency--;
	else if (ctrl0) {
		int port = ctrl0 & 31, r = (ctrl0 >> RAESW_PHY_MII_REGNUM_SHIFT) & 31;

		if (ctrl0 & RAESW_PHY_MII_READ) {
			if (!(no_read & BIT(r)))
				flags = RAESW_PHY_MII_READOK | (phy[port][r] << RAESW_PHY_MII_DATA_SHIFT);
		} else if (!(no_write & BIT(r))) {
			phy[port][r] = ctrl0 >> RAESW_PHY_MII_DATA_SHIFT;
			writes[r]++;
			flags = RAESW_PHY_MII_WRITEOK;
		}
		ctrl0 = 0;
	}
	ctrl1 = flags;
	flags = 0;
	return &ctrl1;
}
#define RAESW_REG(r) (*fake_reg(r))
#define HAL_DELAY_US(n) (delays += (n))
#define HAL_DISABLE_INTERRUPTS(x) ((x) = irq_off++, delays = 0)
#define HAL_RESTORE_INTERRUPTS(x) (irq_off = (x), delays_max = delays > delays_max ? delays : delays_max)
#define diag_printf(...) (lines++)
static void enable_mdio(int on) { (void)on; }

int ra305x_act_portmask;
static volatile int phy_watch_on;
#include "phy_recover.h"
int mii_read_register(int phyaddr, int regnum);
void mii_write_register(int phyaddr, int regnum, int val);
#include "mdio_parts.h"

static void ticks(int n)
{
	while (n--)
		ra305x_phy_watch(0, 0);
}

static void reset(int ports)
{
	int i;

	memset(phy, 0, sizeof phy);
	for (i = 0; i < 5; i++) {
		phy[i][PHY_CONTROL_REG] = 0x3100;
		phy[i][PHY_AUTONEG_REMOTE] = 0x41e1;	/* a device at the other end */
	}
	memset(writes, 0, sizeof writes);
	no_read = no_write = link_mask = 0;
	ra305x_act_portmask = ports;
	phy_watch_on = 1;
}

int main(void)
{
	int i;

	alarm(20);	/* a wait without a limit */

	/* a working bus */
	reset(0);
	phy[2][7] = 0xbeef;
	assert(mii_read_register(2, 7) == 0xbeef);
	mii_write_register(3, 8, 0x1234);
	assert(phy[3][8] == 0x1234 && mii_read_register(3, 8) == 0x1234);
	phy[0][7] = 0xffff;
	assert(mii_read_register(0, 7) == 0xffff && !delays_max && !lines);

	/* no answer: the wait ends, the value is not a register value, interrupts restored */
	no_read = no_write = ~0u;
	assert(mii_read_register(2, 7) == -1);
	assert(ra305x_mii_write(2, 7, 1) == -1);
	assert(!irq_off && delays_max > 100 && delays_max <= MDIO_TIMEOUT_US && lines == 2);
	for (i = 0; i < 1000; i++)
		mii_read_register(2, 7);
	assert(lines < 16);	/* not one line each */

	/* a "done" that arrives late is not taken by the next access */
	reset(0);
	no_read = BIT(7);
	assert(mii_read_register(2, 7) == -1);
	flags = RAESW_PHY_MII_READOK | (0x5555u << RAESW_PHY_MII_DATA_SHIFT);
	phy[2][8] = 0x0042;
	no_read = 0;
	latency = 3;
	assert(mii_read_register(2, 8) == 0x0042);

	/* port 0: a device without link; the page cannot be read for a long while. No recovery
	 * starts from that, and what was counted stays */
	reset(1);
	ticks(9);
	no_read = BIT(PHY_AUTONEG_REMOTE);
	ticks(100);
	assert(!writes[PHY_CONTROL_REG]);
	no_read = 0;
	ticks(1);
	assert(writes[PHY_CONTROL_REG] == 1 && phy[0][PHY_CONTROL_REG] == (0x3100 | PHY_CONTROL_AUTONEG_RST));

	/* port 1: the control register cannot be read when an attempt is due: nothing written */
	reset(2);
	no_read = BIT(PHY_CONTROL_REG);
	ticks(10);
	assert(!writes[PHY_CONTROL_REG] && phy[1][PHY_CONTROL_REG] == 0x3100);
	no_read = 0;

	/* port 2: switched off, then nothing answers: switched on again as soon as it can */
	reset(4);
	ticks(10 + 15 + 30);
	assert(phy[2][PHY_CONTROL_REG] & PHY_CONTROL_POWERDOWN);
	no_read = ~0u;
	no_write = ~0u;
	ticks(20);
	assert(phy[2][PHY_CONTROL_REG] & PHY_CONTROL_POWERDOWN);
	no_read = 0;	/* read again, the write still fails */
	ticks(3);
	assert(phy[2][PHY_CONTROL_REG] & PHY_CONTROL_POWERDOWN);
	no_write = 0;
	ticks(1);
	assert(!(phy[2][PHY_CONTROL_REG] & PHY_CONTROL_POWERDOWN));

	/* settings at the start and from the page: a register not read is not written */
	reset(0);
	no_read = BIT(PHY_AUTONEG_ADVERT) | BIT(PHY_STATUS_REG);
	mt7628_ephy_init();
	assert(!writes[PHY_AUTONEG_ADVERT]);
	for (i = 0; i < 5; i++)
		assert(phy[i][PHY_CONTROL_REG] == 0x3100);	/* link unknown: not renegotiated */
	assert(ra305x_esw_setphymode(0, 1) == -1 && !writes[PHY_AUTONEG_ADVERT]);
	no_read = 0;
	for (i = 0; i < 5; i++)
		phy[i][PHY_AUTONEG_ADVERT] = 0x01e1;
	phy[4][PHY_STATUS_REG] = PHY_STATUS_LINK_OK;
	mt7628_ephy_init();
	for (i = 0; i < 5; i++) {
		assert(phy[i][PHY_AUTONEG_ADVERT] == 0x05e1);
		assert(phy[i][PHY_CONTROL_REG] == (i == 4 ? 0x3100 : 0x3300));
	}
	assert(!irq_off);
	puts("PASS: MDIO wait with a limit; a failed access is not written back nor taken for a port without link");
	return 0;
}
