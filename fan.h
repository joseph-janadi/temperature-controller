#include <stdint.h>

/**
 * @brief Enable PWM to fan
 *
 * @return Status: 0 on success, -1 on failure
 */
int fan_init(const uint32_t pwm_period_ns);

/**
 * @brief Disable the fan PWM and reset to default values
 */
void fan_cleanup(void);

/**
 * @brief Set PWM duty cycle to the fan
 *
 * @param[in] duty_cycle_ns Duty cycle high in nanoseconds
 * @return Status: 0 on success, -1 on failure
 */
int fan_set_duty(uint32_t duty_cycle_ns);

/**
 * @brief Get fan RPM
 *
 * @param[out] rpm Fan RPM
 * @return Status: 0 on success, -1 on failure
 */
int fan_get_rpm(uint16_t *rpm);
