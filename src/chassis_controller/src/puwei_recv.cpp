#include <google/protobuf/empty.pb.h>
#include <grpcpp/ext/proto_server_reflection_plugin.h>
#include <grpcpp/grpcpp.h>
#include <grpcpp/health_check_service_interface.h>
#include <toml++/toml.h>

#include <iostream>
#include <mutex>
#include <memory>
#include <string>

#include "chassis_control.h"
#include "chassis_controller.grpc.pb.h"

using google::protobuf::Empty;
using grpc::Server;
using grpc::ServerBuilder;
using grpc::ServerContext;
using grpc::Status;
using grpc::StatusCode;
using lrc::chassis_controller::ChassisController;
using lrc::chassis_controller::Command;

namespace {

std::mutex g_chassis_mutex;
std::string g_serial_dev;

Status HandleCommand(const Command& cmd) {
  ChassisData payload{};
  payload.aim_x_vel = cmd.linear().x();
  payload.aim_z_vel = cmd.angular().z();
  
  std::cout << "[INFO] Received command - x: " << payload.aim_x_vel 
            << ", z: " << payload.aim_z_vel << std::endl;
  
  if (!updateChassisInfo(&payload)) {
    std::cerr << "[ERROR] Modbus update failed when sending command."
              << std::endl;
    return Status(StatusCode::INTERNAL, "Failed to update chassis via Modbus");
  }
  return Status::OK;
}

class PuWeiGrpcService final : public ChassisController::Service {
 public:
  Status sendCommand(ServerContext* ctx, const Command* req,
                     Empty*) override {
    static_cast<void>(ctx);
    return HandleCommand(*req);
  }

  Status sendCommands(ServerContext* ctx,
                      grpc::ServerReader<Command>* reader, Empty*) override {
    static_cast<void>(ctx);
    Command req;
    while (reader->Read(&req)) {
      auto status = HandleCommand(req);
      if (!status.ok()) {
        return status;
      }
    }
    return Status::OK;
  }
};

}  

int main(int argc, char* argv[]) {
  static_cast<void>(argc);
  static_cast<void>(argv);

  if (!chassisInit(g_serial_dev)) {
    std::cerr << "[ERROR] Failed to initialize chassis serial connection."
              << std::endl;
    return 1;
  }

  grpc::EnableDefaultHealthCheckService(true);
  grpc::reflection::InitProtoReflectionServerBuilderPlugin();

  std::string listen_addr = "0.0.0.0:50055";
  try {
    auto cfg = toml::parse_file("../../../config/defaults.toml");
    const auto& svc = cfg["services"]["chassis_controller"];
    std::string port = svc["port"].value_or("50055");
    listen_addr = "0.0.0.0:" + port;
  } catch (const std::exception& ex) {
    std::cerr << "[WARN] Failed to parse config/defaults.toml: " << ex.what()
              << ". Using default listen address " << listen_addr << std::endl;
  }

  PuWeiGrpcService service;
  ServerBuilder builder;
  builder.AddListeningPort(listen_addr, grpc::InsecureServerCredentials());
  builder.RegisterService(&service);

  std::unique_ptr<Server> server(builder.BuildAndStart());
  if (!server) {
    std::cerr << "[ERROR] Failed to start gRPC server on " << listen_addr
              << std::endl;
    return 1;
  }

  std::cout << "[INFO] PuWei gRPC server listening on " << listen_addr
            << std::endl;

  server->Wait();
  return 0;
}