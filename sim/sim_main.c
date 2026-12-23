/* Board gia lap: firmware that chay theo thoi gian thuc, UART qua TCP 127.0.0.1. */
#include <winsock2.h>
#include <windows.h>
#include <timeapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "pwm.h"
#include "rpm.h"
#include "safety.h"
#include "uart_link.h"
#include "watchdog.h"

int fw_main(void);

#define RX_SIZE 65536u
#define REJOIN_MS 400u

static SOCKET listener = INVALID_SOCKET, client = INVALID_SOCKET;
static uint32_t accept_after;
static struct { char c; bool error; } rx[RX_SIZE];
static unsigned rx_head, rx_tail;
static uint32_t rx_errors;
static bool rx_lost;
static bool await_safe;   /* vua mat khach, cho 4 kenh ve 1000 */
static uint32_t lost_at;
static uint16_t pulse[4] = {1000, 1000, 1000, 1000};
static bool fake_rpm;

uint32_t HAL_GetTick(void)
{
    static LARGE_INTEGER freq, start;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start);
    }
    QueryPerformanceCounter(&now);
    return (uint32_t)((now.QuadPart - start.QuadPart) * 1000 / freq.QuadPart);
}

uint32_t __get_PRIMASK(void) { return 0; }
void __set_PRIMASK(uint32_t v) { (void)v; }
void __disable_irq(void)
{
    /* chi Error_Handler cua main.c goi: firmware dung han */
    fputs("SIM: firmware vao Error_Handler\n", stderr);
    exit(3);
}

static void rx_push(char c, bool error)
{
    unsigned next = (rx_head + 1u) % RX_SIZE;
    if (next == rx_tail) {
        rx_lost = true;   /* day thi mat byte nhu UART that; byte ke mang co loi */
        return;
    }
    rx[rx_head].c = c;
    rx[rx_head].error = error || rx_lost;
    if (rx[rx_head].error) {
        rx_errors++;
    }
    rx_lost = false;
    rx_head = next;
}

/* mat TCP = mat day: vut moi byte ton, huy dong dang do */
static void drop_client(void)
{
    closesocket(client);   /* bo luon phan con trong socket */
    client = INVALID_SOCKET;
    rx_head = rx_tail = 0;
    rx_lost = false;
    rx_push('#', true);
    rx_push('\n', false);
    lost_at = HAL_GetTick();
    await_safe = true;
    puts("SIM LOST");
    fflush(stdout);
    accept_after = HAL_GetTick() + REJOIN_MS + 1u;
}

/* chi nhan khach moi khi 4 kenh 1000 us va khong con trang thai co the chay */
static bool outputs_stopped(void)
{
    return pulse[0] == 1000 && pulse[1] == 1000 && pulse[2] == 1000 && pulse[3] == 1000;
}

static bool safe_to_accept(void)
{
    const char *s = safety_state_name();
    if (!outputs_stopped()) {
        return false;
    }
    return strcmp(s, "DISARMED") == 0 || strcmp(s, "FAILSAFE") == 0 || strcmp(s, "EMERGENCY_STOP") == 0;
}

static void net_poll(void)
{
    u_long nonblock = 1;
    if (await_safe && outputs_stopped()) {
        await_safe = false;
        printf("SIM SAFE %u\n", (unsigned)(HAL_GetTick() - lost_at));  /* ms tu luc mat khach */
        fflush(stdout);
    }
    if (client == INVALID_SOCKET) {
        if ((int32_t)(HAL_GetTick() - accept_after) < 0 || !safe_to_accept()) {
            return;
        }
        client = accept(listener, NULL, NULL);
        if (client != INVALID_SOCKET) {
            BOOL on = TRUE;
            ioctlsocket(client, FIONBIO, &nonblock);
            setsockopt(client, IPPROTO_TCP, TCP_NODELAY, (char *)&on, sizeof(on));
        }
        return;
    }
    /* luon doc het socket (co gioi han) de thay ngat ket noi ngay */
    for (int k = 0; k < 256; k++) {
        char buf[256];
        int n = recv(client, buf, sizeof(buf), 0);
        if (n > 0) {
            for (int i = 0; i < n; i++) {
                rx_push(buf[i], false);
            }
            continue;
        }
        if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
            drop_client();
        }
        break;
    }
}

void pwm_init(void) { for (int i = 0; i < 4; i++) pulse[i] = 1000; }
void pwm_write_us(uint8_t motor, uint16_t us)
{
    if (motor < 4) {
        pulse[motor] = us < 1000 ? 1000 : us > 2000 ? 2000 : us;
    }
}

void uart_link_init(void) {}
bool uart_link_read(char *out, bool *error)
{
    if (rx_head == rx_tail) {
        return false;
    }
    *out = rx[rx_tail].c;
    *error = rx[rx_tail].error;
    rx_tail = (rx_tail + 1u) % RX_SIZE;
    return true;
}
void uart_link_write(const char *text)
{
    /* khong co khach thi mat, giong day UART khong cam */
    if (client != INVALID_SOCKET) {
        send(client, text, (int)strlen(text), 0);
    }
}
uint32_t uart_link_error_count(void) { return rx_errors; }
void uart_link_irq(void) {}

void rpm_init(void) {}
void rpm_irq(void) {}
int32_t rpm_read(uint32_t now)
{
    (void)now;
    return fake_rpm ? (int32_t)(pulse[0] - 1000) * 10 : -1;
}

bool watchdog_caused_reset(void) { return false; }
void watchdog_start(void) {}
void watchdog_refresh(void)
{
    /* goi 1 lan moi vong lap: nhan du lieu mang roi nghi 1 ms */
    Sleep(1);
    net_poll();
}

int main(int argc, char **argv)
{
    int port = 5555;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--rpm") == 0) {
            fake_rpm = true;
        } else {
            fprintf(stderr, "Dung: uav4_sim.exe [--port 5555] [--rpm]\n");
            return 2;
        }
    }

    WSADATA wsa;
    struct sockaddr_in addr = {0};
    int len = sizeof(addr);
    u_long nonblock = 1;
    BOOL on = TRUE;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return 2;
    }
    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char *)&on, sizeof(on));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    addr.sin_port = htons((u_short)port);
    if (bind(listener, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(listener, 4) != 0) {
        fprintf(stderr, "SIM: khong mo duoc cong %d\n", port);
        return 2;
    }
    getsockname(listener, (struct sockaddr *)&addr, &len);
    ioctlsocket(listener, FIONBIO, &nonblock);
    timeBeginPeriod(1);
    HAL_GetTick();
    printf("SIM READY %d\n", ntohs(addr.sin_port));
    fflush(stdout);
    return fw_main();
}
