#pragma once
// The few MCU registers and HAL calls the application layer touches.
#include <Arduino.h>

struct SimRtcRegisters {
  uint32_t BKP[20];
  uint32_t &BKP0R = BKP[0], &BKP1R = BKP[1], &BKP2R = BKP[2], &BKP3R = BKP[3],
           &BKP4R = BKP[4], &BKP5R = BKP[5], &BKP6R = BKP[6], &BKP7R = BKP[7],
           &BKP8R = BKP[8], &BKP9R = BKP[9], &BKP10R = BKP[10],
           &BKP11R = BKP[11], &BKP12R = BKP[12], &BKP13R = BKP[13],
           &BKP14R = BKP[14], &BKP15R = BKP[15], &BKP16R = BKP[16],
           &BKP17R = BKP[17], &BKP18R = BKP[18], &BKP19R = BKP[19];
};
struct SimPwrRegisters {
  uint32_t CR1, CR2, CR3, CR4, SR1, SR2, SCR;
};
extern SimRtcRegisters sim_rtc_registers;
extern SimPwrRegisters sim_pwr_registers;
#define RTC (&sim_rtc_registers)
#define PWR (&sim_pwr_registers)

#define PWR_CR2_PVME1 (1U << 4)
#define PWR_SR2_PVMO1 (1U << 12)
extern uint32_t SystemCoreClock;

#define LL_RCC_SYS_CLKSOURCE_STATUS_PLL 0x0CU
#define LL_RCC_SYS_CLKSOURCE_STATUS_Pos 2U
#define RCC_CFGR_SWS_Pos 2U
#define LL_RCC_LSEDRIVE_MEDIUMHIGH 0U
inline uint32_t LL_RCC_GetSysClkSource() {
  return LL_RCC_SYS_CLKSOURCE_STATUS_PLL;
}
inline uint32_t LL_RCC_LSE_IsEnabled() { return 1; }
inline uint32_t LL_RCC_LSE_IsReady() { return 1; }
inline void LL_RCC_LSE_Enable() {}
inline void LL_RCC_LSE_SetDriveCapability(uint32_t) {}
inline uint32_t HAL_RCC_GetSysClockFreq() { return 32000000; }
inline uint32_t HAL_GetDEVID() { return 0x495; }
inline uint32_t HAL_GetREVID() { return 0x2003; }
inline void HAL_PWR_EnableBkUpAccess() {}
inline void NVIC_SystemReset() { sim::system_reset = true; }
