// autonomous_driving —— 自动驾驶系统接口
// 对应文档: ../自动驾驶.md
// 职责: 感知/定位/预测/规划/控制/冗余安全的系统级接口聚合（SAE L2-L4）。
#pragma once

#include <cstdint>
#include <cstddef>

namespace ad {

// ---- 自动化等级（SAE J3016） ----
enum class automation_level {
    l2_partial = 0,   // 部分自动化：横向+纵向，驾驶员监控
    l3_conditional,   // 有条件自动化：ODD 内系统负责，驾驶员接管兜底
    l4_high,          // 高度自动化：限定场景无需驾驶员
};

// ---- 运行设计域（ODD） ----
struct odd_condition {
    const char *road_type;    // 道路类型（高速/城市）
    const char *weather;      // 天气（晴/雨/雪）
    const char *speed_range;  // 速度范围
};

// ---- 自动驾驶系统接口聚合 ----
struct autonomous_driving_system {
    // 感知（多传感器融合：相机/激光雷达/毫米波雷达，见 ai/vision-pipeline）
    struct perception {
        int (*fuse_sensors)(const void *camera_frame, const void *lidar_cloud,
                            const void *radar_tracks, void *fused_objects);
        int (*detect_objects)(const void *frame, void *object_list);
        int (*track_objects)(const void *fused_objects, void *track_list);
    } perception;

    // 定位（GNSS/IMU/高精地图/SLAM，见 platform/gps + kernel/realtime）
    struct localization {
        int (*update_pose)(const void *gnss_fix, const void *imu_sample,
                           void *vehicle_pose);
        int (*match_map)(const void *pose, const void *hd_map, void *lane_ref);
        int (*relocalize)(void);  // 定位丢失重定位
    } localization;

    // 预测（障碍物未来轨迹预测，见 ai/nn-basics）
    struct prediction {
        int (*predict_trajectory)(const void *track_list, double horizon_s,
                                  void *trajectory_set);
        int (*predict_intent)(const void *track_list, void *intent_list);
    } prediction;

    // 规划（全局路径 + 局部轨迹，见 concurrency/fsm）
    struct planning {
        int (*plan_global_route)(const void *origin, const void *destination,
                                 const void *hd_map, void *route);
        int (*plan_local_trajectory)(const void *route, const void *fused_objects,
                                     const void *trajectory_set, void *trajectory);
        int (*replan)(void);  // 障碍物/环境变化触发重规划
    } planning;

    // 控制（横纵向：转向/油门/制动，见 kernel/realtime + platform/can）
    struct control {
        int (*compute_steering)(const void *trajectory, const void *vehicle_pose,
                                double *steering_angle);
        int (*compute_throttle)(const void *trajectory, double *throttle);
        int (*compute_brake)(const void *trajectory, const void *fused_objects,
                             double *brake);
        int (*actuate)(double steering_angle, double throttle, double brake);
    } control;

    // 冗余安全（fail-operational 监控 + 接管，见 kernel/security + foundation/misra）
    struct safety {
        int (*monitor_redundancy)(void);          // 双冗余计算单元仲裁
        int (*request_handover)(void);            // 请求驾驶员接管
        int (*trigger_emergency)(void);           // 最小风险机动/安全停车
        int (*report_fault)(void *fault_record);  // 故障记录（黑匣子）
    } safety;
};

// ---- 系统生命周期 ----
int ad_system_init(autonomous_driving_system *sys, automation_level level,
                   const odd_condition *odd);
int ad_system_start(autonomous_driving_system *sys);
int ad_system_stop(autonomous_driving_system *sys);
int ad_system_handover(autonomous_driving_system *sys);      // 主动接管请求
int ad_system_emergency_stop(autonomous_driving_system *sys);

} // namespace ad
