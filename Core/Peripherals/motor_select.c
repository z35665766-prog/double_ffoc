#include "motor_select.h"

/* 默认仅电机 A 转动；改为 MOTOR_SELECT_B 或 MOTOR_SELECT_BOTH 可切换。 */
volatile MotorSelect g_motorSelect = MOTOR_SELECT_A;
