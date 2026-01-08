#include <arpa/inet.h>
#include <google/protobuf/empty.pb.h>
#include <grpcpp/ext/proto_server_reflection_plugin.h>
#include <grpcpp/grpcpp.h>
#include <grpcpp/health_check_service_interface.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <toml++/toml.h>
#include <unistd.h>
#include <Eigen/Dense>
#include <cerrno>
#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "lite_controller.grpc.pb.h"

#pragma pack(push, 1)
struct remote_msg_end {
  char head;              // 0xAA-aloha 0xBB-quest
  char mode;             // 0-joint 1-epos
  float base_vel[3];
  float arm_pos_exp_l[3];//位置
  float arm_att_exp_l[3];//姿态
  float arm_q_exp_l[7];
  float cap_l;            //夹爪
  float arm_pos_exp_r[3];
  float arm_att_exp_r[3];
  float arm_q_exp_r[7];
  float cap_r;
  float waist_exp[4];
  float head_exp[3];//头姿态
  float flt_rate;
  char car_mode;         
  float car_vel[3];//腰位置
  float car_pos[3];//腰姿态
  int enable;
  int disable;
  int switch_mode;
  float car_translation;//车前进速度
  float car_rotation;//车旋转速度
  uint16_t crc;
};
#pragma pack(pop)

using grpc::Server;
using grpc::ServerBuilder;
using grpc::ServerContext;
using grpc::Status;
using grpc::StatusCode;

using google::protobuf::Empty;
using lrc::lite_controller::Command;
using lrc::lite_controller::Config;
using lrc::lite_controller::EndPayload;
using lrc::lite_controller::NeckPose;
using lrc::lite_controller::LiteController;
using lrc::lite_controller::Signal;
using lrc::lite_controller::WaistPose;

static std::mutex g_cache_mutex;
static EndPayload g_last_end_payload;
static Config g_last_config;
static NeckPose g_last_neck_pose;
static WaistPose g_last_waist_pose;
static float g_car_translation = 0.0f;
static float g_car_rotation = 0.0f;
static int g_reset = 0;
static int g_udp_sock = -1;
static struct sockaddr_in g_udp_remote;
static std::atomic<bool> g_udp_sending_active{false};
static std::thread* g_udp_sender_thread = nullptr;
static std::atomic<std::chrono::steady_clock::time_point> g_last_command_time{std::chrono::steady_clock::now()};
static std::atomic<bool> g_timeout_check_active{false};
static std::thread* g_timeout_check_thread = nullptr;
float buildbuild = 0.0;
bool fuwei = false;
float time_hz = 100;


uint16_t crc16_ccitt(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (int j = 0; j < 8; ++j) {
            if (crc & 0x8000)
                crc = (crc << 1) ^ 0x1021;
            else
                crc <<= 1;
        }
    }
    return crc;
}

Eigen::Vector3d RotationToPose_nei(const Eigen::Matrix3d& rotation_matrix) {
  double pitch = std::asin(-rotation_matrix(2, 0));
  double roll, yaw;

  if (std::abs(rotation_matrix(2, 0)) < 0.999999) {
      roll = std::atan2(rotation_matrix(2, 1), rotation_matrix(2, 2));
      yaw  = std::atan2(rotation_matrix(1, 0), rotation_matrix(0, 0));
  } else {
      roll = 0.0;
      yaw  = std::atan2(-rotation_matrix(0, 1), rotation_matrix(1, 1));
  }
  Eigen::Vector3d euler_angles_zhong,euler_angles_nei;
  euler_angles_zhong << yaw, pitch, roll;
  euler_angles_nei[0] = roll;
  euler_angles_nei[1] = pitch;
  euler_angles_nei[2] = yaw;
  return euler_angles_nei;
}

Eigen::Matrix3d poseToHomogeneousMatrix(const Eigen::Vector3d& euler_angles)
{
Eigen::Matrix3d rotation_to_homogeneous_Matrix;
  rotation_to_homogeneous_Matrix.setZero();
  rotation_to_homogeneous_Matrix = Eigen::AngleAxisd(euler_angles[2], Eigen::Vector3d::UnitZ()) *
                                  Eigen::AngleAxisd(euler_angles[1], Eigen::Vector3d::UnitY()) *
                                  Eigen::AngleAxisd(euler_angles[0], Eigen::Vector3d::UnitX());

  return rotation_to_homogeneous_Matrix;
}

Eigen::VectorXd bezierInterpolationEEF_dan(const Eigen::VectorXd& P0, const Eigen::VectorXd& P1, double t)
{
  Eigen::VectorXd bezier_dan_arm_pose = Eigen::VectorXd::Zero(6);
  Eigen::Vector3d bezier_dan_Pose0, bezier_dan_Rot0, bezier_dan_Pose1, bezier_dan_Rot1, bezier_dan_interpolatedPosition, bezier_dan_interpolatedRxyz;
  Eigen::Quaterniond bezier_dan_Q0, bezier_dan_Q1 ,bezier_dan_interpolatedOrientation;
    for (size_t i = 0; i < 3; i++)
    {
        bezier_dan_Pose0[i] = P0[i];
        bezier_dan_Rot0[i] = P0[i+3];
        bezier_dan_Pose1[i] = P1[i];
        bezier_dan_Rot1[i] = P1[i+3];

    }
    Eigen::Matrix3d bezier_dan_max0 = poseToHomogeneousMatrix(bezier_dan_Rot0);
    Eigen::Matrix3d bezier_dan_max1 = poseToHomogeneousMatrix(bezier_dan_Rot1);
    // 将旋转矩阵转换为四元数
    bezier_dan_Q0 = Eigen::Quaterniond(bezier_dan_max0);
    bezier_dan_Q1 = Eigen::Quaterniond(bezier_dan_max1);
    // 使用贝塞尔曲线对位置进行插值
    bezier_dan_interpolatedPosition[0] = (1.0 - t) * bezier_dan_Pose0[0] + t * bezier_dan_Pose1[0];
    bezier_dan_interpolatedPosition[1] = (1.0 - t) * bezier_dan_Pose0[1] + t * bezier_dan_Pose1[1];
    bezier_dan_interpolatedPosition[2] = (1.0 - t) * bezier_dan_Pose0[2] + t * bezier_dan_Pose1[2];

    // 使用Slerp对四元数进行插值
    bezier_dan_interpolatedOrientation = bezier_dan_Q0.slerp(t, bezier_dan_Q1);
    Eigen::Matrix3d bezier_dan_interpolatedRotationMatrix = bezier_dan_interpolatedOrientation.toRotationMatrix();
    bezier_dan_interpolatedRxyz = RotationToPose_nei(bezier_dan_interpolatedRotationMatrix);
    for (size_t i = 0; i < 3; i++)
    {
        bezier_dan_arm_pose[i] = bezier_dan_interpolatedPosition[i];
        bezier_dan_arm_pose[i+3] = bezier_dan_interpolatedRxyz[i];
    }
    return bezier_dan_arm_pose;
}
Eigen::VectorXd left_bezier_dan  = Eigen::VectorXd::Zero(6);
Eigen::VectorXd right_bezier_dan = Eigen::VectorXd::Zero(6);
Eigen::VectorXd waist_bezier_dan = Eigen::VectorXd::Zero(6);

Eigen::VectorXd left_bezier_dan_exp(6);
Eigen::VectorXd right_bezier_dan_exp(6);
Eigen::VectorXd waist_bezier_dan_exp(6);



static bool init_udp_socket(const std::string& ip, uint16_t port) {
  g_udp_sock = socket(AF_INET, SOCK_DGRAM, 0);
  if (g_udp_sock < 0) {
    std::cerr << "[ERROR] Create UDP socket failed: " << strerror(errno)
              << std::endl;
    return false;
  }

  sockaddr_in local{};
  std::memset(&local, 0, sizeof(local));
  local.sin_family = AF_INET;
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  local.sin_port = htons(0);
  if (bind(g_udp_sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) !=0) {
    std::cerr << "[ERROR] Bind local UDP failed: " << strerror(errno)
              << std::endl;
    close(g_udp_sock);
    g_udp_sock = -1;
    return false;
  }

  std::memset(&g_udp_remote, 0, sizeof(g_udp_remote));
  g_udp_remote.sin_family = AF_INET;
  g_udp_remote.sin_port = htons(port);
  if (inet_aton(ip.c_str(), &g_udp_remote.sin_addr) == 0) {
    std::cerr << "[ERROR] Invalid UDP target IP: " << ip << std::endl;
    close(g_udp_sock);
    g_udp_sock = -1;
    return false;
  }

  std::cout << "UDP client initialized " << ip << ":" << port << std::endl;
  return true;
}

static bool send_cached_state_via_udp() {
  if (g_udp_sock < 0) {
    return false;
  }
left_bezier_dan_exp<<-0.45, 0.3, 0,-0, -1.56988, 0;
right_bezier_dan_exp<<-0.45, -0.3, -0,0, -1.56988, -0;
waist_bezier_dan_exp<<0, 0, 0.45,0, 0, 0;
  remote_msg_end msg;
  std::memset(&msg, 0, sizeof(msg));

  msg.head = 0xBB;  
  msg.mode = 1;    


  msg.arm_pos_exp_l[0] = -0.45;  
  msg.arm_pos_exp_l[1] = 0.3;  
  msg.arm_pos_exp_l[2] = 0.0; 
  msg.arm_pos_exp_l[3] = -1.5707; 
  msg.arm_pos_exp_l[4] = 0.0; 
  msg.arm_pos_exp_l[5] = 0.0; 
  msg.arm_pos_exp_r[0] = -0.45;  
  msg.arm_pos_exp_r[1] = -0.3;  
  msg.arm_pos_exp_r[2] = 0.0; 
  msg.arm_pos_exp_r[3] = 1.5707; 
  msg.arm_pos_exp_r[4] = 0.0; 
  msg.arm_pos_exp_r[5] = 0.0; 
  msg.car_pos[0] = 0.0;
  msg.car_pos[1] = 0.0;
  msg.car_pos[2] = 0.45;
  msg.car_vel[0] = 0.0;
  msg.car_vel[1] = 0.0;
  msg.car_vel[2] = 0.0;


  EndPayload end_payload;
  Config config_payload;
  NeckPose neck_pose;
  WaistPose waist_pose;
  float car_translation;
  float car_rotation;
  int current_reset;
// car_translation=0.0;
// car_rotation=0.0;
  {
    std::lock_guard<std::mutex> lk(g_cache_mutex);
    end_payload = g_last_end_payload;
    config_payload = g_last_config;
    neck_pose = g_last_neck_pose;
    waist_pose = g_last_waist_pose;
    car_translation = g_car_translation;
    car_rotation = g_car_rotation;
    current_reset = g_reset;
  }
  
  msg.enable = config_payload.enable();
  msg.disable = config_payload.disable();
  
  msg.car_translation = car_translation*0.6;
  msg.car_rotation = -car_rotation*0.5;


  if (waist_pose.waist_size() >= 6) {
    for (int i = 0; i < 3; ++i) {
      msg.car_pos[i] = waist_pose.waist(i);
    }
    msg.car_vel[0] = 0;
    msg.car_vel[1] = waist_pose.waist(3);
    msg.car_vel[2] = waist_pose.waist(5);
    msg.head_exp[1] = -waist_pose.waist(3)-0.2;
    msg.head_exp[2] = waist_pose.waist(5);
  }
  const auto& left_end = end_payload.end().left();
  if (left_end.size() >= 6) {
    msg.arm_pos_exp_l[0] = left_end[2];
    msg.arm_pos_exp_l[1] = left_end[0];
    msg.arm_pos_exp_l[2] = left_end[1];
    msg.arm_att_exp_l[0] = left_end[3];
    msg.arm_att_exp_l[1] = left_end[4];
    msg.arm_att_exp_l[2] = left_end[5];
  }

  const auto& right_end = end_payload.end().right();
  if (right_end.size() >= 6) {
    msg.arm_pos_exp_r[0] = right_end[2];
    msg.arm_pos_exp_r[1] = -right_end[0];
    msg.arm_pos_exp_r[2] = -right_end[1];
    msg.arm_att_exp_r[0] = right_end[3];
    msg.arm_att_exp_r[1] = right_end[4];
    msg.arm_att_exp_r[2] = right_end[5];
  }

  const auto& left_effector = end_payload.effector().left();
  if (left_effector.size() > 0) {
    msg.cap_l = left_effector[0]; 
  }
  const auto& right_effector = end_payload.effector().right();
  if (right_effector.size() > 0) {
    msg.cap_r = right_effector[0];  
  }

  // const auto& neck = neck_pose.neck();
  // if (neck.size() >0) {
  //   msg.head_exp[0] = 0;
  //   msg.head_exp[1] = waist_pose.waist(3);
  //   msg.head_exp[2] = waist_pose.waist(5);
  // }

  Eigen::Matrix3d hand_new_old_left,hand_new_old_right;
  hand_new_old_left <<   0.0000000,  0.0000000, -1.0000000,
  -1.0000000,  0.0000000, -0.0000000,
   0.0000000,  1.0000000,  0.0000000 ;//LIGHT


  hand_new_old_right <<  0.0000000, -0.0000000, -1.0000000,
   1.0000000,  0.0000000,  0.0000000,
   0.0000000, -1.0000000,  0.0000000 ;//RIGHT

  Eigen::Vector3d left_att_vec(msg.arm_att_exp_l[0], msg.arm_att_exp_l[1], msg.arm_att_exp_l[2]);
  Eigen::Vector3d right_att_vec(msg.arm_att_exp_r[0], msg.arm_att_exp_r[1], msg.arm_att_exp_r[2]);
  
  Eigen::Matrix3d old_left_rad = poseToHomogeneousMatrix(left_att_vec);
  Eigen::Matrix3d old_right_rad = poseToHomogeneousMatrix(right_att_vec);
  Eigen::Matrix3d new_left_rad = old_left_rad * hand_new_old_left;
  Eigen::Matrix3d new_right_rad = old_right_rad * hand_new_old_right;
  Eigen::Vector3d left_rad_new = RotationToPose_nei(new_left_rad);
  Eigen::Vector3d right_rad_new = RotationToPose_nei(new_right_rad);
  
  const double rad_to_deg = 180.0 / M_PI;
  Eigen::Vector3d left_deg_new = left_rad_new * rad_to_deg;
  Eigen::Vector3d right_deg_new = right_rad_new * rad_to_deg;
  left_deg_new[0]=-left_deg_new[0];
  left_deg_new[2]=-left_deg_new[2];
  msg.arm_att_exp_l[0] = left_deg_new[0]/57.3;
  msg.arm_att_exp_l[1] = left_deg_new[1]/57.3;
  msg.arm_att_exp_l[2] = left_deg_new[2]/57.3;
  msg.arm_att_exp_r[0] = right_deg_new[0]/57.3;
  msg.arm_att_exp_r[1] = right_deg_new[1]/57.3;
  msg.arm_att_exp_r[2] = right_deg_new[2]/57.3;
static int last_reset = 0;
if((current_reset > last_reset))
{
    if (fuwei==false)
    {
      buildbuild = 0.0;
    }
    fuwei = true;
    
}

  if(!fuwei) {
  // if (waist_pose.waist_size() >= 6) {
    for (int i = 0; i < 3; ++i) {
      waist_bezier_dan[i] = msg.car_pos[i];
    }
    waist_bezier_dan[3] = 0;
    waist_bezier_dan[4] = msg.car_vel[1];
    waist_bezier_dan[5] = msg.car_vel[2];
  // }
if (left_end.size() >= 6)
{     
      // left_bezier_dan[0]=left_end[2];
      // left_bezier_dan[1]=left_end[0];
      // left_bezier_dan[2]=left_end[1];
      // left_bezier_dan[3]=left_deg_new[0]/57.3;
      // left_bezier_dan[4]=left_deg_new[1]/57.3;
      // left_bezier_dan[5]=left_deg_new[2]/57.3;


      left_bezier_dan[0]=msg.arm_pos_exp_l[0];
      left_bezier_dan[1]=msg.arm_pos_exp_l[1];
      left_bezier_dan[2]=msg.arm_pos_exp_l[2];
      left_bezier_dan[3]=msg.arm_pos_exp_l[3];
      left_bezier_dan[4]=msg.arm_pos_exp_l[4];
      left_bezier_dan[5]=msg.arm_pos_exp_l[5];

}
if (right_end.size() >= 6)
{     
      // right_bezier_dan[0]=right_end[2];
      // right_bezier_dan[1]=-right_end[0];
      // right_bezier_dan[2]=-right_end[1];
      // right_bezier_dan[3]=right_deg_new[0]/57.3;
      // right_bezier_dan[4]=right_deg_new[1]/57.3;
      // right_bezier_dan[5]=right_deg_new[2]/57.3;

      right_bezier_dan[0]=msg.arm_pos_exp_r[0];
      right_bezier_dan[1]=msg.arm_pos_exp_r[1];
      right_bezier_dan[2]=msg.arm_pos_exp_r[2];
      right_bezier_dan[3]=msg.arm_pos_exp_r[3];
      right_bezier_dan[4]=msg.arm_pos_exp_r[4];
      right_bezier_dan[5]=msg.arm_pos_exp_r[5];

}
  }
  else
  {

  if (buildbuild<=time_hz)
  {
    float tim = buildbuild/time_hz;
    Eigen::VectorXd waist_exp = bezierInterpolationEEF_dan(waist_bezier_dan,waist_bezier_dan_exp,tim);
    Eigen::VectorXd left_exp = bezierInterpolationEEF_dan(left_bezier_dan,left_bezier_dan_exp,tim);
    Eigen::VectorXd right_exp = bezierInterpolationEEF_dan(right_bezier_dan,right_bezier_dan_exp,tim);
    msg.arm_pos_exp_l[0] = left_exp[0];
    msg.arm_pos_exp_l[1] = left_exp[1];
    msg.arm_pos_exp_l[2] = left_exp[2];
    msg.arm_pos_exp_r[0] = right_exp[0];
    msg.arm_pos_exp_r[1] = right_exp[1];
    msg.arm_pos_exp_r[2] = right_exp[2];
    msg.arm_att_exp_l[0] = left_exp[3];
    msg.arm_att_exp_l[1] = left_exp[4];
    msg.arm_att_exp_l[2] = left_exp[5];
    msg.arm_att_exp_r[0] = right_exp[3];
    msg.arm_att_exp_r[1] = right_exp[4];
    msg.arm_att_exp_r[2] = right_exp[5];
    msg.car_pos[0] = waist_exp[0];
    msg.car_pos[1] = waist_exp[1];
    msg.car_pos[2] = waist_exp[2];
    msg.car_vel[0] = waist_exp[3];
    msg.car_vel[1] = waist_exp[4];
    msg.car_vel[2] = waist_exp[5];

    if (buildbuild==time_hz)
    {
      fuwei = false;
    }
    
    // std::cout<<"tim:  "<<tim<<std::endl;
  }


  }

last_reset = current_reset;

  buildbuild = buildbuild + 1.0;
    if (buildbuild>1000.0)
    {
      buildbuild = 300.0;
    }

// msg.car_pos[0] = msg.car_pos[0]*2.0;
// msg.car_pos[1] = msg.car_pos[1]*2.0;
// msg.car_pos[2] = msg.car_pos[2]*2.0 -0.45;
// msg.car_vel[0] = msg.car_vel[0]*2.0;
// msg.car_vel[1] = msg.car_vel[1]*2.0;
// msg.car_vel[2] = msg.car_vel[2]*2.0;

          std::cout 
            << "[MSG] L pos(mm): "
            << msg.arm_pos_exp_l[0] << ", "
            << msg.arm_pos_exp_l[1] << ", "
            << msg.arm_pos_exp_l[2]
            << " | L att: "
            << msg.arm_att_exp_l[0] << ", "
            << msg.arm_att_exp_l[1] << ", "
            << msg.arm_att_exp_l[2]
            << " | R pos(mm): "
            << msg.arm_pos_exp_r[0] << ", "
            << msg.arm_pos_exp_r[1] << ", "
            << msg.arm_pos_exp_r[2]
            << " | R att: "
            << msg.arm_att_exp_r[0] << ", "
            << msg.arm_att_exp_r[1] << ", "
            << msg.arm_att_exp_r[2]
            << " | car_vel: "
            << msg.car_vel[0] << ", "
            << msg.car_vel[1] << ", "
            << msg.car_vel[2]
            << " | car_pos: "
            << msg.car_pos[0] << ", "
            << msg.car_pos[1] << ", "
            << msg.car_pos[2]
            << " | car_translation: " << msg.car_translation
            << " | car_rotation: " << msg.car_rotation
            << " | head_exp: "
            << msg.head_exp[0] << ", "
            << msg.head_exp[1] << ", "
            << msg.head_exp[2]
            << std::endl;



          if (msg.disable == 1)
          {
            std::cout<<"enable/disable: "<<msg.enable<<"  "<<msg.disable<<std::endl;
          }
          
// 先清 0
msg.crc = 0;

// 计算 crc（不包含 crc 字段本身）
msg.crc = crc16_ccitt(
    reinterpret_cast<uint8_t*>(&msg),
    sizeof(remote_msg_end) - sizeof(msg.crc)
);

  ssize_t sent = sendto(g_udp_sock, &msg, sizeof(msg), 0,
                        reinterpret_cast<sockaddr*>(&g_udp_remote),
                        sizeof(g_udp_remote));

  if (sent < 0) {
    std::cerr << "[UDP] send failed: " << strerror(errno) << std::endl;
    return false;
  }

  if (sent != sizeof(msg)) {
    std::cerr << "[UDP] send incomplete: sent " << sent << " bytes, expected "
              << sizeof(msg) << std::endl;
    return false;
  }

  return true;
}

static void udp_sender_thread_func() {
  constexpr int hz = 100;
  constexpr auto interval = std::chrono::milliseconds(1000 / hz);
  
  while (g_udp_sending_active.load()) {
    auto start_time = std::chrono::steady_clock::now();
    
    // 发送UDP数据
    send_cached_state_via_udp();
    
    // 计算剩余时间，确保精确的100Hz频率
    auto elapsed = std::chrono::steady_clock::now() - start_time;
    auto sleep_time = interval - elapsed;
    
    if (sleep_time > std::chrono::milliseconds(0)) {
      std::this_thread::sleep_for(sleep_time);
    }
  }
}

static bool start_udp_sender_thread() {
  if (g_udp_sock < 0) {
    return false;
  }
  
  if (g_udp_sender_thread != nullptr) {
    return true; // 线程已经在运行
  }
  
  g_udp_sending_active.store(true);
  g_udp_sender_thread = new std::thread(udp_sender_thread_func);
  std::cout << "UDP sender thread started at 100Hz" << std::endl;
  return true;
}

static void stop_udp_sender_thread() {
  if (g_udp_sender_thread == nullptr) {
    return;
  }
  
  g_udp_sending_active.store(false);
  if (g_udp_sender_thread->joinable()) {
    g_udp_sender_thread->join();
  }
  delete g_udp_sender_thread;
  g_udp_sender_thread = nullptr;
  std::cout << "UDP sender thread stopped" << std::endl;
}

static void timeout_check_thread_func() {
  constexpr auto timeout_threshold = std::chrono::milliseconds(200); // 200ms 超时
  constexpr auto check_interval = std::chrono::milliseconds(50);    // 每50ms检查一次
  
  while (g_timeout_check_active.load()) {
    auto now = std::chrono::steady_clock::now();
    auto last_time = g_last_command_time.load();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_time);
    
    if (elapsed > timeout_threshold) {
      // 超时，重置 car_translation 和 car_rotation
      std::lock_guard<std::mutex> lk(g_cache_mutex);
      g_car_translation = 0.0f;
      g_car_rotation = 0.0f;
    }
    
    std::this_thread::sleep_for(check_interval);
  }
}

static bool start_timeout_check_thread() {
  if (g_timeout_check_thread != nullptr) {
    return true; // 线程已经在运行
  }
  
  g_timeout_check_active.store(true);
  g_last_command_time.store(std::chrono::steady_clock::now());
  g_timeout_check_thread = new std::thread(timeout_check_thread_func);
  std::cout << "Timeout check thread started (200ms timeout)" << std::endl;
  return true;
}

static void stop_timeout_check_thread() {
  if (g_timeout_check_thread == nullptr) {
    return;
  }
  
  g_timeout_check_active.store(false);
  if (g_timeout_check_thread->joinable()) {
    g_timeout_check_thread->join();
  }
  delete g_timeout_check_thread;
  g_timeout_check_thread = nullptr;
  std::cout << "Timeout check thread stopped" << std::endl;
}

class LiteControllerServiceImpl final : public LiteController::Service {
 public:
  Status sendCommand(ServerContext* ctx, const Command* req, Empty*) override {
    {
      std::lock_guard<std::mutex> lk(g_cache_mutex);
      g_car_translation = req->linear().x();
      g_car_rotation = req->angular().z();
    }
    // 更新最后接收命令的时间
    g_last_command_time.store(std::chrono::steady_clock::now());
    return Status::OK;
  }

  Status sendEndAction(ServerContext* ctx, const EndPayload* req,
                       Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_end_payload = *req;
      }
      return Status::OK;
  }

  Status setConfig(ServerContext* ctx, const Config* req, Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_config = *req;
      }
      return Status::OK;
  }

  Status setReset(ServerContext* ctx, const Signal* req, Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_reset = req->reset();
      }
      return Status::OK;
  }

  Status setNeckPose(ServerContext* ctx, const NeckPose* req, Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_neck_pose = *req;
      }
      return Status::OK;
  }

  Status setWaistPose(ServerContext* ctx, const WaistPose* req,
                      Empty*) override {
      
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_waist_pose = *req;
      }
      return Status::OK;
  }

  Status sendCommands(ServerContext* ctx, grpc::ServerReader<Command>* reader, Empty*) override {
    Command cmd;
    while (reader->Read(&cmd)) {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_car_translation = cmd.linear().x();
        g_car_rotation = cmd.angular().z();
      }
    }
    return Status::OK;
  }

  Status sendEndCommands(ServerContext* ctx, grpc::ServerReader<lrc::lite_controller::EndStreamPacket>* reader, Empty*) override {
    lrc::lite_controller::EndStreamPacket packet;
    while (reader->Read(&packet)) {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        if (packet.has_config()) {
          g_last_config = packet.config();
        } else if (packet.has_cmdpacket()) {
          const auto& cmd = packet.cmdpacket();
          if (cmd.has_end()) {
            g_last_end_payload = cmd.end();
          }
          if (cmd.has_neck()) {
            g_last_neck_pose = cmd.neck();
          }
          if (cmd.has_waist()) {
            g_last_waist_pose = cmd.waist();
          }
        }
      }
    }
    return Status::OK;
  }
};

int main(int argc, char* argv[]) {
  grpc::EnableDefaultHealthCheckService(true);
  grpc::reflection::InitProtoReflectionServerBuilderPlugin();

  auto cfg = toml::parse_file("../../../config/defaults.toml");
  std::string grpc_port = cfg["services"]["lite_controller"]["port"].value_or("50060");
  std::string listen_addr = "0.0.0.0:" + grpc_port;

  std::string udp_ip = "192.168.3.12";
  uint16_t udp_port = 3334;  
  if (!init_udp_socket(udp_ip, udp_port)) {
    std::cerr << "Warning: Failed to initialize UDP socket, UDP sending will be disabled" << std::endl;
  } else {
    // 启动UDP发送线程（100Hz）
    start_udp_sender_thread();
  }

  // 启动超时检查线程（检测客户端断连）
  start_timeout_check_thread();

  LiteControllerServiceImpl service;
  ServerBuilder builder;
  builder.AddListeningPort(listen_addr, grpc::InsecureServerCredentials());
  builder.RegisterService(&service);
  std::unique_ptr<Server> server(builder.BuildAndStart());
  std::cout << "Lite Controller gRPC Server listening on " << listen_addr << std::endl;
  
  // 等待服务器运行（阻塞）
  server->Wait();

  // 停止超时检查线程
  stop_timeout_check_thread();

  // 停止UDP发送线程
  stop_udp_sender_thread();

  if (g_udp_sock >= 0) {
    close(g_udp_sock);
  }
  return 0;
}
