#ifndef __CHASSIS_CONTROL_H_
#define __CHASSIS_CONTROL_H_

#include <string>

#include "serial_driver.h"

typedef struct
{
  float aim_x_vel;
  float aim_y_vel;
  float aim_z_vel;
  uint32_t light;

  uint32_t state;
  uint32_t power;
  float voltage;
  float current;
  float vel_x;
  float vel_y;
  float vel_z;
  float odom_x;
  float odom_y;
  float odom_z;
  uint32_t cmd;
  uint32_t io;
  uint32_t err;
} ChassisData;

bool chassisInit(std::string &dev);

bool getVersion(char *data);
bool setText(const char *text);
bool updateChassisInfo(ChassisData *data);
bool setSysCmd(uint32_t cmd);
bool setIo(uint32_t io);

#endif