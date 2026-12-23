/* HAL gia de bien dich Core tren may tinh (gia lap va test). */
#ifndef STM32F4XX_HAL_STUB_H
#define STM32F4XX_HAL_STUB_H
#include <stddef.h>
#include <stdint.h>

enum { HAL_OK = 0 };
typedef int HAL_StatusTypeDef;

/* clock trong main.c */
typedef struct { int PLLState, PLLSource, PLLM, PLLN, PLLP, PLLQ; } RCC_PLLInitTypeDef;
typedef struct { int OscillatorType, HSEState; RCC_PLLInitTypeDef PLL; } RCC_OscInitTypeDef;
typedef struct { int ClockType, SYSCLKSource, AHBCLKDivider, APB1CLKDivider, APB2CLKDivider; } RCC_ClkInitTypeDef;
enum {
    RCC_OSCILLATORTYPE_HSE = 1, RCC_HSE_ON = 1, RCC_PLL_ON = 2, RCC_PLLSOURCE_HSE = 1,
    RCC_PLLP_DIV2 = 2, RCC_CLOCKTYPE_HCLK = 1, RCC_CLOCKTYPE_SYSCLK = 2,
    RCC_CLOCKTYPE_PCLK1 = 4, RCC_CLOCKTYPE_PCLK2 = 8, RCC_SYSCLKSOURCE_PLLCLK = 2,
    RCC_SYSCLK_DIV1 = 0, RCC_HCLK_DIV4 = 4, RCC_HCLK_DIV2 = 2, FLASH_LATENCY_5 = 5,
    PWR_REGULATOR_VOLTAGE_SCALE1 = 1
};
#define __HAL_RCC_PWR_CLK_ENABLE() ((void)0)
#define __HAL_PWR_VOLTAGESCALING_CONFIG(x) ((void)0)
#define __HAL_RCC_GPIOA_CLK_ENABLE() ((void)0)
#define __HAL_RCC_TIM5_CLK_ENABLE() ((void)0)
#define __HAL_RCC_USART1_CLK_ENABLE() ((void)0)
static inline void HAL_Init(void) {}
static inline int HAL_RCC_OscConfig(RCC_OscInitTypeDef *p) { (void)p; return HAL_OK; }
static inline int HAL_RCC_ClockConfig(RCC_ClkInitTypeDef *p, int l) { (void)p; (void)l; return HAL_OK; }

uint32_t HAL_GetTick(void);
uint32_t __get_PRIMASK(void);
void __disable_irq(void);
void __set_PRIMASK(uint32_t value);

/* thanh ghi gia cho rpm.c va uart_link.c */
typedef struct { volatile uint32_t CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT, PSC, ARR, CCR1, CCR2, CCR3, CCR4; } TIM_TypeDef;
typedef struct { volatile uint32_t SR, DR, BRR, CR1, CR2, CR3, GTPR; } USART_TypeDef;
typedef struct { volatile uint32_t MODER, IDR, ODR; } GPIO_TypeDef;
extern TIM_TypeDef fake_tim5;
extern USART_TypeDef fake_usart1;
extern GPIO_TypeDef fake_gpioa;
#define TIM5 (&fake_tim5)
#define USART1 (&fake_usart1)
#define GPIOA (&fake_gpioa)

typedef struct { uint32_t Pin, Mode, Pull, Speed, Alternate; } GPIO_InitTypeDef;
enum {
    GPIO_PIN_0 = 1u << 0, GPIO_PIN_9 = 1u << 9, GPIO_PIN_10 = 1u << 10,
    GPIO_MODE_AF_PP = 2, GPIO_NOPULL = 0, GPIO_PULLUP = 1, GPIO_PULLDOWN = 2,
    GPIO_SPEED_FREQ_LOW = 0, GPIO_SPEED_FREQ_MEDIUM = 1, GPIO_SPEED_FREQ_HIGH = 2,
    GPIO_SPEED_FREQ_VERY_HIGH = 3, GPIO_AF2_TIM5 = 2, GPIO_AF7_USART1 = 7
};
typedef struct { uint32_t Prescaler, CounterMode, Period, ClockDivision, RepetitionCounter, AutoReloadPreload; } TIM_Base_InitTypeDef;
typedef struct { TIM_TypeDef *Instance; TIM_Base_InitTypeDef Init; } TIM_HandleTypeDef;
typedef struct { uint32_t ICPolarity, ICSelection, ICPrescaler, ICFilter; } TIM_IC_InitTypeDef;
enum {
    TIM_COUNTERMODE_UP = 0, TIM_CLOCKDIVISION_DIV1 = 0, TIM_AUTORELOAD_PRELOAD_DISABLE = 0,
    TIM_ICPOLARITY_RISING = 0, TIM_ICPOLARITY_FALLING = 2, TIM_ICSELECTION_DIRECTTI = 1,
    TIM_ICPSC_DIV1 = 0, TIM_CHANNEL_1 = 0
};
#define TIM_SR_UIF 0x01u
#define TIM_SR_CC1IF 0x02u
#define TIM_SR_CC1OF 0x200u
#define TIM_DIER_CC1IE 0x02u
#define TIM_CCER_CC1E 0x01u
#define TIM_CR1_CEN 0x01u

typedef struct { uint32_t BaudRate, WordLength, StopBits, Parity, Mode, HwFlowCtl, OverSampling; } UART_InitTypeDef;
typedef struct { USART_TypeDef *Instance; UART_InitTypeDef Init; } UART_HandleTypeDef;
enum {
    UART_WORDLENGTH_8B = 0, UART_STOPBITS_1 = 0, UART_PARITY_NONE = 0, UART_MODE_TX_RX = 0x0C,
    UART_HWCONTROL_NONE = 0, UART_OVERSAMPLING_16 = 0
};
#define USART_SR_PE 0x001u
#define USART_SR_FE 0x002u
#define USART_SR_NE 0x004u
#define USART_SR_ORE 0x008u
#define USART_SR_IDLE 0x010u
#define USART_SR_RXNE 0x020u
#define USART_SR_TC 0x040u
#define USART_SR_TXE 0x080u
#define USART_CR1_RE 0x004u
#define USART_CR1_TE 0x008u
#define USART_CR1_IDLEIE 0x010u
#define USART_CR1_RXNEIE 0x020u
#define USART_CR1_TCIE 0x040u
#define USART_CR1_TXEIE 0x080u
#define USART_CR1_PEIE 0x100u
#define USART_CR3_EIE 0x001u

typedef enum { USART1_IRQn = 37, TIM5_IRQn = 50 } IRQn_Type;
void HAL_GPIO_Init(GPIO_TypeDef *port, GPIO_InitTypeDef *init);
int HAL_TIM_IC_Init(TIM_HandleTypeDef *htim);
int HAL_TIM_IC_ConfigChannel(TIM_HandleTypeDef *htim, TIM_IC_InitTypeDef *ic, uint32_t channel);
int HAL_UART_Init(UART_HandleTypeDef *huart);
void HAL_NVIC_SetPriority(IRQn_Type irq, uint32_t preempt, uint32_t sub);
void HAL_NVIC_EnableIRQ(IRQn_Type irq);
#endif
