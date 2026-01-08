#include "chassis_control.h"
#include <iostream>
#define MAX_TIMEOUT_CNT 50

uint32_t err_cnt = 0;
SerialDriver driver;

bool chassisInit(std::string &dev) { return driver.init(dev, 1, B115200); }

bool check(int ret)
{
  err_cnt += (ret == 0 ? 0 : 1);
  if (err_cnt > MAX_TIMEOUT_CNT)
  {
    std::string dev;
    err_cnt = 0;
    if (driver.init(dev, 1, B115200))
      std::cout << "chassis init with port " << dev << std::endl;
    else
      std::cout << "lost chassis com port" << std::endl;
  }
  return !ret;
}

bool getVersion(char *data) { return driver.getVersion(data); }
bool setText(const char *text) { return driver.setText(text); }

bool updateChassisInfo(ChassisData *data)
{
  return check(driver.readWriteHoldingRegs(0x00, 26, (uint16_t *)&(data->state),
                                           0x40, 8, (uint16_t *)data));
}

bool setSysCmd(uint32_t cmd)
{
  return check(driver.writeHoldingRegs(0x14, 2, (uint16_t *)&cmd));
}

bool setIo(uint32_t io)
{
  return check(driver.writeHoldingRegs(0x16, 2, (uint16_t *)&io));
}
