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
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "upper_controller.grpc.pb.h"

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
  float head_exp[3];
  float flt_rate;
  char car_mode;         
  float car_vel[3];//腰位置
  float car_pos[3];//腰姿态
  int enable;
  int disable;
  int switch_mode;
  float car_translation;
  float car_rotation;
};
#pragma pack(pop)

using grpc::Server;
using grpc::ServerBuilder;
using grpc::ServerContext;
using grpc::Status;
using grpc::StatusCode;

using google::protobuf::Empty;
using lrc::upper_controller::ArmPayload;
using lrc::upper_controller::Config;
using lrc::upper_controller::EndPayload;
using lrc::upper_controller::NeckPose;
using lrc::upper_controller::UpperController;
using lrc::upper_controller::WaistPose;

static std::mutex g_cache_mutex;
static EndPayload g_last_end_payload;
static ArmPayload g_last_arm_payload;
static Config g_last_config;
static NeckPose g_last_neck_pose;
static WaistPose g_last_waist_pose;

static int g_udp_sock = -1;
static struct sockaddr_in g_udp_remote;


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

  remote_msg_end msg;
  std::memset(&msg, 0, sizeof(msg));

  msg.head = 0xBB;  
  msg.mode = 1;    

  EndPayload end_payload;
  ArmPayload arm_payload;
  Config config_payload;
  NeckPose neck_pose;
  WaistPose waist_pose;

  {
    std::lock_guard<std::mutex> lk(g_cache_mutex);
    end_payload = g_last_end_payload;
    arm_payload = g_last_arm_payload;
    config_payload = g_last_config;
    neck_pose = g_last_neck_pose;
    waist_pose = g_last_waist_pose;
  }
  if (config_payload.arm_mode() == 6) {
    msg.enable = 1;
    msg.disable = 0;
  } else if (config_payload.arm_mode() == 5) {
    msg.enable = 0;
    msg.disable = 1;
  }
  if (waist_pose.waist_size() >= 6) {
    for (int i = 0; i < 3; ++i) {
      msg.car_pos[i] = waist_pose.waist(i);
      msg.car_vel[0] =0;
      msg.car_vel[1] = waist_pose.waist(3);
      msg.car_vel[2] = waist_pose.waist(5);
    }
  }
  const auto& left_end = end_payload.end().left();
  if (left_end.size() >= 6) {
    msg.arm_pos_exp_l[0] = left_end[2]*1000;
    msg.arm_pos_exp_l[1] = left_end[0]*1000;
    msg.arm_pos_exp_l[2] = left_end[1]*1000;
    msg.arm_att_exp_l[0] = left_end[3];
    msg.arm_att_exp_l[1] = left_end[4];
    msg.arm_att_exp_l[2] = left_end[5];
  }

  const auto& right_end = end_payload.end().right();
  if (right_end.size() >= 6) {
    msg.arm_pos_exp_r[0] = right_end[2]*1000;
    msg.arm_pos_exp_r[1] = -right_end[0]*1000;
    msg.arm_pos_exp_r[2] = -right_end[1]*1000;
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
  msg.arm_att_exp_l[0] = left_deg_new[0];
  msg.arm_att_exp_l[1] = left_deg_new[1];
  msg.arm_att_exp_l[2] = left_deg_new[2];
  msg.arm_att_exp_r[0] = right_deg_new[0];
  msg.arm_att_exp_r[1] = right_deg_new[1];
  msg.arm_att_exp_r[2] = right_deg_new[2];

  
  std::cout << "[MSG] L pos(mm): "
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
            << std::endl;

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

class UpperControllerServiceImpl final : public UpperController::Service {
 public:
  Status sendEndAction(ServerContext* ctx, const EndPayload* req,
                       Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_end_payload = *req;
      }
      if (!send_cached_state_via_udp()) {
        std::cerr << "Failed to send EndPayload via UDP" << std::endl;
      }
      return Status::OK;
  }

  Status sendArmAction(ServerContext* ctx, const ArmPayload* req,
                       Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_arm_payload = *req;
      }
      if (!send_cached_state_via_udp()) {
        std::cerr << "Failed to send ArmPayload via UDP" << std::endl;
      }
      return Status::OK;
  }

  Status setConfig(ServerContext* ctx, const Config* req, Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_config = *req;
      }
      if (!send_cached_state_via_udp()) {
        std::cerr << "Failed to send Config via UDP" << std::endl;
      }
      return Status::OK;
  }

  Status setNeckPose(ServerContext* ctx, const NeckPose* req, Empty*) override {
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_neck_pose = *req;
      }
      if (!send_cached_state_via_udp()) {
        std::cerr << "Failed to send NeckPose via UDP" << std::endl;
      }
      return Status::OK;
  }

  Status setWaistPose(ServerContext* ctx, const WaistPose* req,
                      Empty*) override {
      
      {
        std::lock_guard<std::mutex> lk(g_cache_mutex);
        g_last_waist_pose = *req;
      }
      if (!send_cached_state_via_udp()) {
        std::cerr << "Failed to send WaistPose via UDP" << std::endl;
      }
      return Status::OK;
  }
};

int main(int argc, char* argv[]) {
  grpc::EnableDefaultHealthCheckService(true);
  grpc::reflection::InitProtoReflectionServerBuilderPlugin();

  auto cfg = toml::parse_file("../../../config/defaults.toml");
  std::string grpc_port = cfg["services"]["upper_controller"]["port"].value_or("50053");
  std::string listen_addr = "0.0.0.0:" + grpc_port;

  std::string udp_ip = "192.168.1.12";
  uint16_t udp_port = 3334;  
  // std::string udp_ip = "192.168.1.239";
  // uint16_t udp_port = 8888;  
  if (!init_udp_socket(udp_ip, udp_port)) {
    std::cerr << "Warning: Failed to initialize UDP socket, UDP sending will be disabled" << std::endl;
  }

  UpperControllerServiceImpl service;
  ServerBuilder builder;
  builder.AddListeningPort(listen_addr, grpc::InsecureServerCredentials());
  builder.RegisterService(&service);
  std::unique_ptr<Server> server(builder.BuildAndStart());
  std::cout << "Upper Controller gRPC Server listening on " << listen_addr << std::endl;
  server->Wait();

  if (g_udp_sock >= 0) {
    close(g_udp_sock);
  }
  return 0;
}
