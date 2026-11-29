find_package(PkgConfig REQUIRED)
pkg_check_modules(ZMLX REQUIRED IMPORTED_TARGET GLOBAL libibverbs libmlx5)
set(CMAKE_REQUIRED_LIBRARIES PkgConfig::ZMLX)
check_cxx_source_compiles([=[
  #include <infiniband/verbs.h>
  #include <infiniband/mlx5dv.h>
  int main() {
    ibv_qp_init_attr_ex attr{};
    mlx5dv_qp_init_attr dv{};
    attr.qp_type = IBV_QPT_RAW_PACKET;
    attr.comp_mask = IBV_QP_INIT_ATTR_PD | IBV_QP_INIT_ATTR_SEND_OPS_FLAGS;
    attr.send_ops_flags = IBV_QP_EX_WITH_SEND;
    if (auto *qp = mlx5dv_create_qp(nullptr, &attr, &dv)) {
      auto *ex = ibv_qp_to_qp_ex(qp);
      ibv_wr_start(ex);
      ibv_wr_send(ex);
      return ibv_wr_complete(ex);
    }
    return 0;
  }
]=] Z_HAVE_MLX_DIRECT_VERBS)
unset(CMAKE_REQUIRED_LIBRARIES)
if(NOT Z_HAVE_MLX_DIRECT_VERBS)
  message(FATAL_ERROR "Zpkt Mellanox requires mlx5 Direct Verbs raw-packet send APIs")
endif()

z_add_packet_backend(Zpkt_mlx SOURCES ZpktMlxPlugin.cc ZpktMlx.cc ZpktMlxEnv.cc ZpktMlxNif.cc
  ZpktMlxPool.cc ZpktMlxQueue.cc ZpktMlxLoop.cc
  HEADERS ZpktMLXCf.hh ZpktMlx.hh ZpktMlxEnv.hh ZpktMlxNif.hh ZpktMlxPool.hh ZpktMlxQueue.hh ZpktMlxLoop.hh)
target_link_libraries(Zpkt_mlx PRIVATE PkgConfig::ZMLX)
