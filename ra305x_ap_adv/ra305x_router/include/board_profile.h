#ifndef BOARD_PROFILE_H
#define BOARD_PROFILE_H
/*
 * Board profile: hardware differences between the supported MT7628KN boards.
 * BOARD_LV_WR01M = 1: LV-WR01M-V1.1 repeater (GD25Q16C flash, reset on GPIO38)
 * BOARD_LV_WR01M = 0: HX7628_L2 of the original project (reset on GPIO45)
 * The flash chip is detected automatically by the SPI driver.
 */
#ifndef BOARD_LV_WR01M
#define BOARD_LV_WR01M	1
#endif

#if BOARD_LV_WR01M
#define BOARD_NAME		"LV-WR01M"
#define BOARD_RESET_GPIO	38
#else
#define BOARD_NAME		"HX7628_L2"
#define BOARD_RESET_GPIO	45
#endif

#endif /* BOARD_PROFILE_H */
