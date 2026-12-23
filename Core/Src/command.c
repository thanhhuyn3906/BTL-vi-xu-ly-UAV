#include "command.h"
#include "config.h"
#include "motor_control.h"
#include "rpm.h"
#include "safety.h"
#include "uart_link.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char line[CMD_LINE_SIZE];
static uint8_t length;
static bool discard;
static bool after_stop;

static void stop_now(void)
{
    safety_estop();
    motor_stop_all();
}

void command_init(void)
{
    length = 0;
    discard = false;
    after_stop = false;
}

static bool parse_number(const char *text, uint32_t max, uint32_t *value)
{
    if (text == NULL || !isdigit((unsigned char)text[0])) {
        return false;
    }
    char *end;
    unsigned long parsed = strtoul(text, &end, 10);
    if (*end != '\0' || parsed > max) {
        return false;
    }
    *value = (uint32_t)parsed;
    return true;
}

static uint8_t parse_motor(const char *text)
{
    if (text[0] == 'M' && text[1] >= '1' && text[1] <= '4' && text[2] == '\0') {
        return (uint8_t)(text[1] - '1');
    }
    return MOTOR_COUNT;
}

static void send_status(uint32_t now)
{
    char text[220];
    char rpm_text[16] = "NA";
    int32_t rpm = rpm_read(now);

    if (rpm >= 0) {
        snprintf(rpm_text, sizeof(rpm_text), "%ld", (long)rpm);
    }
    snprintf(text, sizeof(text),
             "STATE=%s LINK=%s SET=%lu,%lu,%lu,%lu OUT=%u,%u,%u,%u RPM=%s FS=%lu RXERR=%lu T=%lu\r\n",
             safety_state_name(),
             safety_link_ok(now) ? "OK" : "LOST",
             (unsigned long)motor_target_percent(0), (unsigned long)motor_target_percent(1),
             (unsigned long)motor_target_percent(2), (unsigned long)motor_target_percent(3),
             motor_output_us(0), motor_output_us(1), motor_output_us(2), motor_output_us(3),
             rpm_text, (unsigned long)safety_failsafe_count(),
             (unsigned long)uart_link_error_count(), (unsigned long)now);
    uart_link_write(text);
}

#if CAL_ENABLED
static const char *run_calibration(char *argv[], int argc, uint32_t now)
{
    if (argc == 3 && strcmp(argv[1], "BEGIN") == 0) {
        const char *error = safety_cal_begin(now, parse_motor(argv[2]));
        if (error != NULL) {
            return error;
        }
        motor_stop_all();
        uart_link_write("WARN ESC_POWER_MUST_BE_OFF\r\n");
        return NULL;
    }
    if (argc == 3 && strcmp(argv[1], "HIGH") == 0) {
        uint8_t motor = parse_motor(argv[2]);
        if (!safety_cal_high(now, motor)) {
            return "CAL_NOT_BEGUN";
        }
        motor_calibration_high(motor);
        return NULL;
    }
    if (argc == 2 && strcmp(argv[1], "LOW") == 0) {
        if (safety_state() != STATE_CALIBRATING) {
            return "NOT_CALIBRATING";
        }
        safety_disarm();
        motor_stop_all();
        return NULL;
    }
    return "UNKNOWN_COMMAND";
}
#endif

static const char *run_command(char *argv[], int argc, uint32_t now)
{
    const char *name = argv[0];
    uint32_t value;

    if (argc == 1 && strcmp(name, "STOP") == 0) {
        stop_now();
        return NULL;
    }
    if (argc == 1 && strcmp(name, "DISARM") == 0) {
        if (safety_state() == STATE_FAILSAFE || safety_state() == STATE_ESTOP) {
            return "NEED_RESET";
        }
        safety_disarm();
        motor_stop_all();
        return NULL;
    }
    if (argc == 1 && strcmp(name, "PING") == 0) {
        return NULL;
    }
    if (argc == 1 && strcmp(name, "STATUS") == 0) {
        send_status(now);
        return NULL;
    }
    if (argc == 1 && strcmp(name, "HELP") == 0) {
        uart_link_write("ARM DISARM STOP RESET PING STATUS HELP\r\n"
                        "SET M1..M4 pct | THROTTLE pct | UP pct | DOWN pct\r\n");
#if CAL_ENABLED
        uart_link_write("CAL BEGIN M1..M4 | CAL HIGH M1..M4 | CAL LOW\r\n");
#endif
        return NULL;
    }
    if (argc == 1 && strcmp(name, "RESET") == 0) {
        if (!safety_reset()) {
            return "NOTHING_TO_RESET";
        }
        return NULL;
    }
#if CAL_ENABLED
    if (strcmp(name, "CAL") == 0) {
        return run_calibration(argv, argc, now);
    }
#endif

    bool set_one = argc == 3 && strcmp(name, "SET") == 0;
    bool set_all = argc == 2 && strcmp(name, "THROTTLE") == 0;
    bool up = argc == 2 && strcmp(name, "UP") == 0;
    bool down = argc == 2 && strcmp(name, "DOWN") == 0;

    if (!set_one && !set_all && !up && !down) {
        return "UNKNOWN_COMMAND";
    }
    if (safety_state() != STATE_ARMED) {
        return "NOT_ARMED";
    }
    if (!parse_number(argv[argc - 1], THROTTLE_LIMIT_PCT, &value)) {
        return "BAD_VALUE";
    }
    if (set_one) {
        uint8_t motor = parse_motor(argv[1]);
        if (!motor_set(motor, value)) {
            return "BAD_MOTOR";
        }
    } else if (set_all) {
        motor_set_all(value);
    } else {
        motor_adjust_all(up ? (int32_t)value : -(int32_t)value);
    }
    return NULL;
}

static void execute(char *text, uint32_t now)
{
    char *argv[4];
    int argc = 0;

    for (char *p = text; *p != '\0'; p++) {
        *p = (char)toupper((unsigned char)*p);
    }
    for (char *token = strtok(text, " "); token != NULL; token = strtok(NULL, " ")) {
#if !CAL_ENABLED
        if (argc == 0 && strcmp(token, "CAL") == 0) {
            uart_link_write("ERR CAL_DISABLED\r\n");
            return;
        }
#endif
        if (argc == 4) {
            uart_link_write("ERR TOO_MANY_ARGUMENTS\r\n");
            return;
        }
        argv[argc++] = token;
    }
    if (argc == 0) {
        return;
    }

    if (argc == 1 && strcmp(argv[0], "ARM") == 0) {
        if (safety_arm(now)) {
            safety_feed_link(now);
            motor_stop_all();
            uart_link_write("ACK ARM\r\n");
        } else {
            uart_link_write(safety_link_ok(now) ? "ERR NOT_DISARMED\r\n" : "ERR NO_LINK\r\n");
        }
        return;
    }

    const char *error = run_command(argv, argc, now);
    char reply[48];

    if (error != NULL) {
        snprintf(reply, sizeof(reply), "ERR %s\r\n", error);
        uart_link_write(reply);
        return;
    }
    safety_feed_link(now);
    if (strcmp(argv[0], "PING") != 0 && strcmp(argv[0], "STATUS") != 0) {
        snprintf(reply, sizeof(reply), "ACK %s\r\n", argv[0]);
        uart_link_write(reply);
    }
}

static bool is_stop_line(void)
{
    if (length == CMD_LINE_SIZE) {
        return false;
    }
    uint8_t first = 0;
    uint8_t end = length;
    while (first < end && line[first] == ' ') {
        first++;
    }
    while (end > first && line[end - 1U] == ' ') {
        end--;
    }
    return end - first == 4 && toupper((unsigned char)line[first]) == 'S' &&
           toupper((unsigned char)line[first + 1U]) == 'T' &&
           toupper((unsigned char)line[first + 2U]) == 'O' &&
           toupper((unsigned char)line[first + 3U]) == 'P';
}

void command_poll(uint32_t now)
{
    char c;
    bool error;

    for (uint16_t i = 0; i < UART_RX_SIZE && uart_link_read(&c, &error); i++) {
        if (c == '!') {
            stop_now();
            uart_link_write("ACK STOP\r\n");
            length = 0;
            if (!after_stop) {
                discard = false;
            }
            after_stop = true;
            return;
        } else if (c == '\r' || c == '\n') {
            if (discard || error) {
                if (!after_stop && is_stop_line()) {
                    stop_now();
                    uart_link_write("ACK STOP\r\n");
                } else {
                    uart_link_write("ERR LINE_DISCARDED\r\n");
                }
            } else if (length > 0U) {
                line[length] = '\0';
                execute(line, now);
            }
            command_init();
            return;
        } else if (after_stop) {
            discard = true;
        } else if (length >= CMD_LINE_SIZE - 1U) {
            length = CMD_LINE_SIZE;
            discard = true;
        } else {
            line[length++] = c;
            discard = discard || error || c < ' ' || c > '~';
        }
    }
}
