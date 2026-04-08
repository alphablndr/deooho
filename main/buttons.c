#include "driver/gpio.h"

#include "app_config.h"
#include "buttons.h"

void buttons_init(void)
{
    gpio_config_t btn_conf = {
        .pin_bit_mask = (1ULL << APP_BTN_RECORD_GPIO) |
                        (1ULL << APP_BTN_PLAY_GPIO) |
                        (1ULL << APP_BTN_DELETE_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&btn_conf);
}

button_state_t buttons_read(void)
{
    button_state_t state = {
        .record_pressed = gpio_get_level(APP_BTN_RECORD_GPIO) == 0,
        .play_pressed = gpio_get_level(APP_BTN_PLAY_GPIO) == 0,
        .delete_pressed = gpio_get_level(APP_BTN_DELETE_GPIO) == 0,
    };

    return state;
}
