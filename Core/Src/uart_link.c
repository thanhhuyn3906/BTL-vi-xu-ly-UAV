#include "uart_link.h"
#include "config.h"
#include "main.h"

static UART_HandleTypeDef huart1;
static volatile char rx_data[UART_RX_SIZE];
static volatile bool rx_error[UART_RX_SIZE];
static volatile char tx_data[UART_TX_SIZE];
static volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;
static volatile bool rx_fault_pending;
static volatile bool rx_stop;
static volatile uint32_t error_count;

void uart_link_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();

    gpio.Pin = GPIO_PIN_9 | GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &gpio);

    huart1.Instance = USART1;
    huart1.Init.BaudRate = UART_BAUD;
    huart1.Init.WordLength = UART_WORDLENGTH_8B;
    huart1.Init.StopBits = UART_STOPBITS_1;
    huart1.Init.Parity = UART_PARITY_NONE;
    huart1.Init.Mode = UART_MODE_TX_RX;
    huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart1) != HAL_OK) {
        Error_Handler();
    }

    USART1->CR1 |= USART_CR1_RXNEIE;
    HAL_NVIC_SetPriority(USART1_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
}

void uart_link_irq(void)
{
    uint32_t status = USART1->SR;

    if (status & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE)) {
        char value = (char)USART1->DR;
        bool damaged = (status & (USART_SR_FE | USART_SR_NE)) != 0U;
        bool overrun = (status & USART_SR_ORE) != 0U;
        bool received = (status & USART_SR_RXNE) != 0U;

        if (damaged || overrun) {
            error_count++;
        }
        if (received) {
            uint16_t next = (uint16_t)((rx_head + 1U) % UART_RX_SIZE);
            if (next != rx_tail) {
                rx_data[rx_head] = value;
                rx_error[rx_head] = rx_fault_pending || damaged;
                rx_head = next;
                rx_fault_pending = false;
            } else {
                if (value == '!') {
                    rx_stop = true;
                    rx_fault_pending = false;
                } else {
                    rx_fault_pending = true;
                }
                error_count++;
            }
        }
        // ORE lam mat byte ke tiep byte dang nam trong DR.
        if (overrun || (damaged && !received)) {
            rx_fault_pending = true;
        }
    }

    if ((status & USART_SR_TXE) && (USART1->CR1 & USART_CR1_TXEIE)) {
        if (tx_tail != tx_head) {
            USART1->DR = (uint8_t)tx_data[tx_tail];
            tx_tail = (uint16_t)((tx_tail + 1U) % UART_TX_SIZE);
        } else {
            USART1->CR1 &= ~USART_CR1_TXEIE;
        }
    }
}

bool uart_link_read(char *out, bool *error)
{
    if (!rx_stop && rx_tail == rx_head) {
        return false;
    }
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (rx_stop) {
        rx_tail = rx_head;
        rx_stop = false;
        *out = '!';
        *error = false;
    } else {
        *out = rx_data[rx_tail];
        *error = rx_error[rx_tail];
        rx_tail = (uint16_t)((rx_tail + 1U) % UART_RX_SIZE);
    }
    __set_PRIMASK(primask);
    return true;
}

void uart_link_write(const char *text)
{
    while (*text != '\0') {
        uint16_t next = (uint16_t)((tx_head + 1U) % UART_TX_SIZE);
        if (next == tx_tail) {
            break;
        }
        tx_data[tx_head] = *text++;
        tx_head = next;
    }
    USART1->CR1 |= USART_CR1_TXEIE;
}

uint32_t uart_link_error_count(void)
{
    return error_count;
}
