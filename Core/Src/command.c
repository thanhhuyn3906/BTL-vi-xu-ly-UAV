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

static bool parse_number(const char *text, uint32_t max, uint32_t *value)
{
    if (text == NULL || !isdigit((unsigned char)text[0]) || strlen(text) > 4U) {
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

static void send_status(uint32_t now)
{
    char text[220];
    char rpm_text[16] = "NA";
    int32_t rpm = rpm_read(now);

    if (rpm >= 0) {
        snprintf(rpm_text, sizeof(rpm_text), "%ld", (long)rpm);
    }
    snprintf(text, sizeof(text),
             "STATE=%s LINK=%s SET=%lu,%lu,%lu,%lu OUT=%u,%u,%u,%u RPM=%s FS=%lu RXERR=%lu\r\n",
             safety_state_name(),
             safety_link_ok(now) ? "OK" : "LOST",
             (unsigned long)motor_target_percent(0), (unsigned long)motor_target_percent(1),
             (unsigned long)motor_target_percent(2), (unsigned long)motor_target_percent(3),
             motor_output_us(0), motor_output_us(1), motor_output_us(2), motor_output_us(3),
             rpm_text, (unsigned long)safety_failsafe_count(),
             (unsigned long)uart_link_error_count());
    uart_link_write(text);
}

static const char *run_command(char *argv[], int argc, uint32_t now)
{
    const char *name = argv[0];
    uint32_t value;

    if (argc == 1 && strcmp(name, "STOP") == 0) {
        safety_estop();
        motor_stop_all();
        return NULL;
    }
    if (argc == 1 && strcmp(name, "DISARM") == 0) {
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
                        "SET M1..M4 pct | THROTTLE pct | UP pct | DOWN pct\r\n"
                        "CAL HIGH CONFIRM | CAL LOW\r\n");
        return NULL;
    }
    if (argc == 1 && strcmp(name, "RESET") == 0) {
        if (!safety_reset()) {
            return "NOTHING_TO_RESET";
        }
        return NULL;
    }
    if (argc == 2 && strcmp(name, "CAL") == 0 && strcmp(argv[1], "LOW") == 0) {
        if (safety_state() != STATE_CALIBRATING) {
            return "NOT_CALIBRATING";
        }
        safety_disarm();
        motor_stop_all();
        return NULL;
    }

    if (argc == 3 && strcmp(name, "CAL") == 0 && strcmp(argv[1], "HIGH") == 0 &&
        strcmp(argv[2], "CONFIRM") == 0) {
        if (!safety_calibrate(now)) {
            return "NOT_READY";
        }
        motor_calibration_output(true);
        return NULL;
    }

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
        if (argv[1][0] != 'M' || argv[1][1] < '1' || argv[1][1] > '4' || argv[1][2] != '\0') {
            return "BAD_MOTOR";
        }
        motor_set((uint8_t)(argv[1][1] - '1'), value);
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

void command_poll(uint32_t now)
{
    char c;
    bool error;

    while (uart_link_read(&c, &error)) {
        if (error) {
            discard = true;
        }
        if (c == '!') {
            safety_estop();
            motor_stop_all();
            uart_link_write("ACK STOP\r\n");
            length = 0;
            discard = false;
        } else if (c == '\r' || c == '\n') {
            if (discard) {
                uart_link_write("ERR LINE_DISCARDED\r\n");
            } else if (length > 0U) {
                line[length] = '\0';
                execute(line, now);
            }
            length = 0;
            discard = false;
        } else if (length < CMD_LINE_SIZE - 1U) {
            line[length++] = c;
        } else {
            discard = true;
        }
    }
}
