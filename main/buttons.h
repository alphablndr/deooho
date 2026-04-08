#pragma once

#include <stdbool.h>

typedef struct {
    bool record_pressed;
    bool play_pressed;
    bool delete_pressed;
} button_state_t;

void buttons_init(void);

button_state_t buttons_read(void);
