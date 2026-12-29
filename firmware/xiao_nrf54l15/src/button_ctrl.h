#ifndef BUTTON_CTRL_H
#define BUTTON_CTRL_H

typedef void (*button_press_cb_t)(void);

int button_ctrl_init(button_press_cb_t on_press);

#endif /* BUTTON_CTRL_H */
