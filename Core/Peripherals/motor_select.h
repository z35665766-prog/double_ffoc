#ifndef MOTOR_SELECT_H
#define MOTOR_SELECT_H

#ifdef __cplusplus
extern "C" {
#endif

/* 选择本次启动运行的电机，需在电机任务启动前设置。 */
typedef enum {
  MOTOR_SELECT_A = 0,    /* 仅电机 A 转动 */
  MOTOR_SELECT_B = 1,    /* 仅电机 B 转动 */
  MOTOR_SELECT_BOTH = 2  /* 电机 A、B 同时转动 */
} MotorSelect;

extern volatile MotorSelect g_motorSelect;

#ifdef __cplusplus
}
#endif

#endif /* MOTOR_SELECT_H */
