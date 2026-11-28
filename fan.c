#include "fan.h"
#include <stdio.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <syslog.h>
#include <errno.h>
#include <gpiod.h>

#define PWM_CHIP_NUM        "0"
#define PWM_CHIP_DIR        "/sys/class/pwm/pwmchip" PWM_CHIP_NUM "/"
#define PWM_CHAN_NUM        "1"
#define PWM_CHAN_DIR        PWM_CHIP_DIR "pwm" PWM_CHAN_NUM "/"
#define MAX_BUF_SIZE        16
#define GPIO_DEVICE         "/dev/gpiochip0"
#define NUM_OFFSETS         1
#define EVENT_BUFFER_SIZE   512
#define NSEC_PER_SEC        1000000000L
#define SEC_PER_MIN         60
#define PULSES_PER_ROTATION 2

static struct gpiod_line_request *line_request;
static struct gpiod_edge_event_buffer *event_buffer;

static int gpio_init(void);
static void gpio_cleanup(void);
static int write_to_file(const char *file, const char *val);

int fan_init(const uint32_t pwm_period_ns)
{
    int status;
    char pwm_period_ns_str[MAX_BUF_SIZE];

    // Configure RPM GPIO
    status = gpio_init();
    if (status) {
        syslog(LOG_ERR, "%s: Failed to configure fan gpio", __func__);
        return -1;
    }

    // Convert PWM period to string
    status = snprintf(pwm_period_ns_str, MAX_BUF_SIZE, "%u", pwm_period_ns);
    if (status < 0) {
        syslog(LOG_ERR, "%s: Failed to convert fan pwm_period_ns to string",
                __func__);
        return -1;
    }

    // Export PWM channel for use with sysfs
    status = write_to_file(PWM_CHIP_DIR "export", PWM_CHAN_NUM);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to export PWM channel %s", PWM_CHAN_NUM,
                __func__);
        return -1;
    }

    // Set PWM period
    status = write_to_file(PWM_CHAN_DIR "period", pwm_period_ns_str);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to set channel %s period", PWM_CHAN_NUM,
                __func__);
        return -1;
    }

    // Enable PWM
    status = write_to_file(PWM_CHAN_DIR "enable", "1");
    if (status) {
        syslog(LOG_ERR, "%s: Failed to enable PWM channel %s", PWM_CHAN_NUM,
                __func__);
        return -1;
    }

    return 0;
}

void fan_cleanup(void)
{
    int status;

    // Disable PWM
    status = write_to_file(PWM_CHAN_DIR "enable", "0");
    if (status) {
        syslog(LOG_ERR, "%s: Failed to disable PWM channel %s", PWM_CHAN_NUM,
                __func__);
    }

    // Unexport PWM channel
    status = write_to_file(PWM_CHIP_DIR "unexport", PWM_CHAN_NUM);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to unexport PWM channel %s", PWM_CHAN_NUM,
                __func__);
    }

    // Close GPIO chip
    gpio_cleanup();
}

static int gpio_init(void)
{
    int status, ret = -1;
    struct gpiod_chip *chip;
    struct gpiod_line_settings *settings;
    struct gpiod_line_config *line_cfg;
    const unsigned int offsets[NUM_OFFSETS] = {13};
    struct gpiod_request_config *req_cfg;

    // Open GPIO chip
    chip = gpiod_chip_open(GPIO_DEVICE);
    if (!chip) {
        syslog(LOG_ERR, "%s: Failed to open GPIO chip", __func__);
    }

    // Set up line settings
    settings = gpiod_line_settings_new();
    if (!settings) {
        syslog(LOG_ERR, "%s: Failed to create GPIO line settings object",
                __func__);
        goto close_chip;
    }
    status = gpiod_line_settings_set_direction(settings,
            GPIOD_LINE_DIRECTION_INPUT);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to set GPIO line direction", __func__);
        goto free_line_settings;
    }
    status = gpiod_line_settings_set_edge_detection(settings,
            GPIOD_LINE_EDGE_FALLING);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to set GPIO line edge detection", __func__);
        goto free_line_settings;
    }

    // Set up line configuration
    line_cfg = gpiod_line_config_new();
    if (!line_cfg) {
        syslog(LOG_ERR, "%s: Failed to create new gpio line config object",
                __func__);
        goto free_line_settings;
    }
    status = gpiod_line_config_add_line_settings(line_cfg, offsets, NUM_OFFSETS,
            settings);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to add gpio line settings to config",
                __func__);
        goto free_line_config;
    }

    // Set up kernel and user event buffer sizes
    req_cfg = gpiod_request_config_new();
    if (!req_cfg) {
        syslog(LOG_ERR, "%s: Failed to create GPIO request config object",
                __func__);
        goto free_line_config;
    }
    gpiod_request_config_set_event_buffer_size(req_cfg, EVENT_BUFFER_SIZE);
    event_buffer = gpiod_edge_event_buffer_new(EVENT_BUFFER_SIZE);
    if (!event_buffer) {
        syslog(LOG_ERR, "%s: Failed to create edge event buffer", __func__);
        goto free_request_config;
    }

    // Request gpio lines
    line_request = gpiod_chip_request_lines(chip, req_cfg, line_cfg);
    if (!line_request) {
        syslog(LOG_ERR, "%s: Failed to get GPIO line request object", __func__);
        goto free_request_config;
    }

    ret = 0;

    // Free these structs even on success
free_request_config:
    gpiod_request_config_free(req_cfg);
free_line_config:
    gpiod_line_config_free(line_cfg);
free_line_settings:
    gpiod_line_settings_free(settings);
close_chip:
    gpiod_chip_close(chip);

    return ret;
}

static void gpio_cleanup(void)
{
    gpiod_line_request_release(line_request);
    line_request = NULL;
    gpiod_edge_event_buffer_free(event_buffer);
    event_buffer = NULL;
}

int fan_set_duty(uint32_t duty_cycle_ns)
{
    int status;
    char pwm_duty_cycle_ns_str[MAX_BUF_SIZE];

    // Convert duty cycle to string
    status = snprintf(pwm_duty_cycle_ns_str, MAX_BUF_SIZE, "%u", duty_cycle_ns);
    if (status < 0) {
        syslog(LOG_ERR, "%s: Failed to convert fan duty_cycle_ns to string",
                __func__);
        return -1;
    }

    // Set duty cycle
    status = write_to_file(PWM_CHAN_DIR "duty_cycle", pwm_duty_cycle_ns_str);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to set channel %s duty cycle", __func__,
                PWM_CHAN_NUM);
        return -1;
    }

    return 0;
}

int fan_get_rpm(uint16_t *rpm)
{
    int event_pending, num_events;
    struct gpiod_edge_event *event_i, *event_f;
    uint64_t t_i, t_f, dt_ns;

    // Get number of edge events
    event_pending = gpiod_line_request_wait_edge_events(line_request, 0);
    if (event_pending < 0) {
        syslog(LOG_ERR, "%s: Failed to wait for GPIO line edge events",
                __func__);
        return -1;
    }
    else if (event_pending == 0) {
        *rpm = 0;
    }
    else {
        num_events = gpiod_line_request_read_edge_events(line_request, event_buffer,
                EVENT_BUFFER_SIZE);
        if (num_events < 0) {
            syslog(LOG_ERR, "%s: Failed to read GPIO line edge events",
                    __func__);
            return -1;
        }
        // Get the time between the first and last event in the buffer
        event_i = gpiod_edge_event_buffer_get_event(event_buffer, 0);
        event_f = gpiod_edge_event_buffer_get_event(event_buffer, num_events-1);
        t_i = gpiod_edge_event_get_timestamp_ns(event_i);
        t_f = gpiod_edge_event_get_timestamp_ns(event_f);
        dt_ns = t_f - t_i;
        if (dt_ns == 0) {
            *rpm = 0;
            return 0;
        }
        *rpm = (uint64_t)(num_events - 1) * NSEC_PER_SEC * SEC_PER_MIN / dt_ns /
            PULSES_PER_ROTATION;
    }

    return 0;
}

static int write_to_file(const char *file, const char *val)
{
    int fd, status;
    size_t num_bytes_to_write;
    ssize_t num_bytes_written;

    fd = open(file, O_WRONLY);
    if (fd < 0) {
        syslog(LOG_ERR, "%s: Failed to open file %s: %s", file, strerror(errno),
                __func__);
        return -1;
    }

    num_bytes_to_write = strlen(val);
    num_bytes_written = write(fd, val, num_bytes_to_write);
    if (num_bytes_written < 0) {
        syslog(LOG_ERR, "%s: Failed to write %s to file %s: %s", __func__, val,
                file, strerror(errno));
        return -1;
    }
    if ((size_t)num_bytes_written != num_bytes_to_write) {
        syslog(LOG_ERR, "%s: Failed to write %s to file %s: %zd of %zu bytes "
                "written", __func__, val, file, num_bytes_written,
                num_bytes_to_write);
        return -1;
    }

    status = close(fd);
    if (status) {
        syslog(LOG_ERR, "%s: Failed to close file %s: %s",  __func__, file,
                strerror(errno));
        return -1;
    }

    return 0;
}
