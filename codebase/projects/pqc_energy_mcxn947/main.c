/* Energy comparison firmware: ML-KEM-768 keypair + encapsulate.
 *
 * Free-running: repeats a marked burst of N operations, then idles. GPIO P0_29
 * (Arduino D2) is high for the duration of each burst so the PPK2 capture can
 * be windowed afterwards. No serial output during the run: output printed before
 * the port is open would be lost anyway, and the capture is the point.
 *
 * Built twice from the same source:
 *   -DUSE_WOLFSSL=1  -> wolfSSL native wc_MlKemKey_*
 *   -DUSE_WOLFSSL=0  -> PQClean clean C
 */
#include <stdint.h>
#include <string.h>

#include "fsl_debug_console.h"
#include "fsl_gpio.h"
#include "fsl_port.h"
#include "board.h"
#include "app.h"
#include "dwt.h"

#if USE_WOLFSSL
#include "wolfssl/wolfcrypt/settings.h"
#include "wolfssl/wolfcrypt/wc_mlkem.h"
#include "wolfssl/wolfcrypt/random.h"
#else
#include "api.h"
#endif

#define TRIGGER_GPIO  GPIO0
#define TRIGGER_PIN   29U
#define BURST_OPS     500
#define IDLE_LOOPS    40000000u   /* ~1.5 s at 150 MHz, eyeballed */

static void TriggerInit(void)
{
    port_pin_config_t muxCfg = {
        .pullSelect = kPORT_PullDisable,
        .slewRate = kPORT_FastSlewRate,
        .passiveFilterEnable = kPORT_PassiveFilterDisable,
        .openDrainEnable = kPORT_OpenDrainDisable,
        .driveStrength = kPORT_LowDriveStrength,
        .mux = kPORT_MuxAsGpio,
    };
    CLOCK_EnableClock(kCLOCK_Port0);
    PORT_SetPinConfig(PORT0, TRIGGER_PIN, &muxCfg);
    gpio_pin_config_t cfg = {kGPIO_DigitalOutput, 0};
    GPIO_PinInit(TRIGGER_GPIO, TRIGGER_PIN, &cfg);
}

static inline void TrigHigh(void) { GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 1); }
static inline void TrigLow(void)  { GPIO_PinWrite(TRIGGER_GPIO, TRIGGER_PIN, 0); }

#if USE_WOLFSSL
static uint8_t s_ct[1088], s_ss[32];

/* Status of the last burst, printed after it (never during). */
static volatile int s_rc_rng, s_rc_init, s_rc_kp, s_rc_enc, s_done;

static void Burst(void)
{
    WC_RNG rng;
    s_rc_rng = wc_InitRng(&rng);
    if (s_rc_rng != 0) { return; }
    for (int i = 0; i < BURST_OPS; i++) {
        MlKemKey key;
        s_rc_init = wc_MlKemKey_Init(&key, WC_ML_KEM_768, NULL, INVALID_DEVID);
        if (s_rc_init != 0) break;
        s_rc_kp = wc_MlKemKey_MakeKey(&key, &rng);
        s_rc_enc = wc_MlKemKey_Encapsulate(&key, s_ct, s_ss, &rng);
        wc_MlKemKey_Free(&key);
        if (s_rc_kp != 0 || s_rc_enc != 0) break;
        s_done = i + 1;
    }
    wc_FreeRng(&rng);
}
#else
static uint8_t s_pk[1184], s_sk[2400], s_ct[1088], s_ss[32];

static volatile int s_rc_rng, s_rc_init, s_rc_kp, s_rc_enc, s_done;

static void Burst(void)
{
    for (int i = 0; i < BURST_OPS; i++) {
        s_rc_kp = PQCLEAN_MLKEM768_CLEAN_crypto_kem_keypair(s_pk, s_sk);
        s_rc_enc = PQCLEAN_MLKEM768_CLEAN_crypto_kem_enc(s_ct, s_ss, s_pk);
        if (s_rc_kp != 0 || s_rc_enc != 0) break;
        s_done = i + 1;
    }
}
#endif

/* Busy-wait on the cycle counter, which runs at the current core clock. */
static void DelayCycles(uint32_t n)
{
    uint32_t start = dwt_get();
    while ((uint32_t)(dwt_get() - start) < n) { }
}

int main(void)
{
    BOARD_InitHardware();
    dwt_init();
    TriggerInit();
    TrigLow();

    PRINTF("\r\nE,boot,core_hz=%u,ops=%d\r\n", (unsigned)SystemCoreClock, BURST_OPS);

    /* Repeating cycle, so one capture holds several bursts and needs no reset:
         0.5 s busy-wait at 150 MHz  -> baseline for the net-energy figure
         burst of BURST_OPS ops      -> D0 high
         status line on the UART
         2 s busy-wait at 12 MHz     -> clearly low gap between bursts
       Plain WFI at 150 MHz keeps the PLL, flash and SRAM clocked and draws
       nearly the burst current, which is why the first captures showed no
       idle step at all. */
    for (uint32_t cycle = 1;; cycle++) {
        DelayCycles(SystemCoreClock / 2u);              /* 0.5 s baseline */

        s_done = 0;
        dwt_reset();
        TrigHigh();
        Burst();
        TrigLow();
        uint32_t cyc = dwt_get();   /* wraps after 28.6 s at 150 MHz */

        PRINTF("E,done,cycle=%u,ops_done=%d,cycles=%u,ms=%u,rc_rng=%d,rc_init=%d,rc_kp=%d,rc_enc=%d,ss0=%02x%02x%02x%02x\r\n",
               (unsigned)cycle, s_done, (unsigned)cyc,
               (unsigned)(cyc / (SystemCoreClock / 1000u)),
               s_rc_rng, s_rc_init, s_rc_kp, s_rc_enc,
               s_ss[0], s_ss[1], s_ss[2], s_ss[3]);
        DelayCycles(SystemCoreClock / 50u);             /* 20 ms: let the UART drain */

        BOARD_BootClockFRO12M();
        DelayCycles(SystemCoreClock * 2u);              /* 2 s low gap */
        BOARD_BootClockPLL150M();
    }
}
