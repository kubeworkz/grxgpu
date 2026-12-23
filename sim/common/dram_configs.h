// Generated from the Ramulator 2.1 Python config presets.
// Regenerate from the upstream ramulator tree after a preset change.
#ifndef VORTEX_DRAM_CONFIGS_H
#define VORTEX_DRAM_CONFIGS_H

inline constexpr const char kHbm2ConfigYaml[] = R"YAML(
frontend:
  impl: External
  clock_ratio: 1
memory_system:
  impl: GenericDRAM
  clock_ratio: 1
  channel_mapper:
    impl: CacheLineInterleave
    interleave_bits: 0
  controllers:
    - impl: HBM12
      wr_low_watermark: 0.2
      wr_high_watermark: 0.8
      read_buffer_size: 32
      write_buffer_size: 32
      priority_buffer_size: 1568
      scheduler:
        impl: FRFCFS
      refresh_manager:
        impl: AllBank
        scatter_interval: 0
        debug: false
        scope: ""
      row_policy:
        impl: Open
      addr_mapper:
        impl: RoBaRaCoCh
      dram:
        impl: HBM2
        org:
          dq: 64
          count: [1, 2, 2, 4, 4, 32768, 128]
        timing: [2000, 2, 14, 14, 12, 14, 34, 48, 16, 5, 5, 2, 4, 2, 4, 4, 6, 8, 15, 15, 450, 200, 8, 3900, 121, 1000]
        command_cycles: [2, 1, 1, 1, 1, 1, 1, 1, 1]
        command_slot_cycles: 1
        channel_width: 128
        read_latency: 16
        timing_constraints:
          - [0, [0], [0, 1, 2, 7, 8], 2]
          - [1, [3, 5], [3, 5], 2]
          - [1, [4, 6], [4, 6], 2]
          - [1, [3, 5], [4, 6], 15]
          - [1, [4, 6], [3, 5], 13]
          - [1, [3, 5], [2], 5]
          - [1, [4, 6], [2], 23]
          - [1, [0], [0], 4]
          - [1, [0, 8], [0], 14, 4, false, 0]
          - [1, [0, 8], [8], 15, 4, false, 0]
          - [1, [0], [2], 35]
          - [1, [2], [0], 13]
          - [1, [0], [7], 49]
          - [1, [1, 2], [7], 14]
          - [1, [2], [8], 14]
          - [1, [5], [7], 19]
          - [1, [6], [7], 37]
          - [1, [7], [0], 449]
          - [1, [7], [1, 2, 7, 8], 450]
          - [1, [8], [7], 200]
          - [1, [8], [0], 7]
          - [1, [8], [8], 8]
          - [1, [0], [8], 5]
          - [2, [3, 5], [3, 5], 2]
          - [2, [4, 6], [4, 6], 2]
          - [2, [3, 5], [3, 5], 2, 1, true]
          - [2, [4, 6], [4, 6], 2, 1, true]
          - [3, [3, 5], [3, 5], 4]
          - [3, [4, 6], [4, 6], 4]
          - [3, [4, 6], [3, 5], 15]
          - [3, [0], [0], 4]
          - [3, [0], [8], 5]
          - [4, [0], [0], 48]
          - [4, [0], [3, 5], 15]
          - [4, [0], [4, 6], 13]
          - [4, [0], [1], 35]
          - [4, [1], [0], 13]
          - [4, [3], [1], 5]
          - [4, [4], [1], 23]
          - [4, [4], [5], 18]
          - [4, [5], [0], 18]
          - [4, [5], [8], 19]
          - [4, [6], [0], 36]
          - [4, [6], [8], 37]
          - [4, [8], [0], 199]
          - [4, [8], [8], 200]
          - [4, [0], [8], 49]
          - [4, [1], [8], 14]
        data_payload_bytes: 32
)YAML";

inline constexpr const char kHbm3ConfigYaml[] = R"YAML(
frontend:
  impl: External
  clock_ratio: 1
memory_system:
  impl: GenericDRAM
  clock_ratio: 1
  channel_mapper:
    impl: CacheLineInterleave
    interleave_bits: 0
  controllers:
    - impl: HBM34
      wr_low_watermark: 0.2
      wr_high_watermark: 0.8
      read_buffer_size: 32
      write_buffer_size: 32
      priority_buffer_size: 1568
      scheduler:
        impl: FRFCFS
      refresh_manager:
        impl: AllBank
        scatter_interval: 0
        debug: false
        scope: ""
      row_policy:
        impl: Open
      addr_mapper:
        impl: RoBaRaCoCh
      dram:
        impl: HBM3
        org:
          dq: 32
          count: [1, 2, 2, 4, 4, 8192, 256]
        timing: [6400, 4, 40, 62, 30, 52, 90, 142, 66, 18, 20, 4, 8, 6, 8, 10, 14, 20, 34, 48, 4, 832, 640, 832, 640, 26, 12480, 390, 312]
        command_cycles: [3, 1, 1, 2, 2, 2, 2, 1, 1, 1, 1]
        command_slot_cycles: 1
        channel_width: 64
        read_latency: 44
        timing_constraints:
          - [0, [0], [0, 1, 2, 7, 8, 9, 10], 3]
          - [0, [3, 4, 5, 6], [3, 4, 5, 6], 2]
          - [1, [3, 5], [3, 5], 4]
          - [1, [4, 6], [4, 6], 4]
          - [1, [3, 5], [4, 6], 34]
          - [1, [4, 6], [3, 5], 38]
          - [1, [3, 5], [2], 19]
          - [1, [4, 6], [2], 91]
          - [1, [0], [0], 8]
          - [1, [0, 8, 10], [0], 46, 4, false, 0]
          - [1, [0, 8, 10], [8, 10], 48, 4, false, 0]
          - [1, [0], [2], 92]
          - [1, [2], [0], 50]
          - [1, [1, 2], [1, 2], 4]
          - [1, [0], [7], 144]
          - [1, [1, 2], [7], 52]
          - [1, [5], [7], 71]
          - [1, [6], [7], 143]
          - [1, [7], [0], 830]
          - [1, [7], [2, 7, 8, 9, 10], 832]
          - [1, [8], [8, 10], 26]
          - [1, [8], [0], 24]
          - [1, [8], [7, 9], 640]
          - [1, [0], [8], 10]
          - [1, [2], [8, 10], 52]
          - [1, [0], [9], 144]
          - [1, [1, 2], [9], 52]
          - [1, [5], [9], 71]
          - [1, [6], [9], 143]
          - [1, [9], [0], 830]
          - [1, [9], [2, 7, 8, 9, 10], 832]
          - [1, [10], [8, 10], 26]
          - [1, [10], [0], 24]
          - [1, [10], [7, 9], 640]
          - [1, [0], [10], 10]
          - [2, [3, 5], [3, 5], 4]
          - [2, [4, 6], [4, 6], 4]
          - [2, [3, 5], [3, 5], 6, 1, true]
          - [2, [4, 6], [4, 6], 4, 1, true]
          - [3, [3, 5], [3, 5], 8]
          - [3, [4, 6], [4, 6], 8]
          - [3, [4, 6], [3, 5], 44]
          - [3, [0], [0], 10]
          - [3, [0], [8, 10], 12]
          - [3, [8, 10], [0], 8]
          - [4, [0], [0], 142]
          - [4, [0], [3, 5], 63]
          - [4, [0], [4, 6], 31]
          - [4, [0], [1], 92]
          - [4, [1], [0], 50]
          - [4, [3], [1], 19]
          - [4, [4], [1], 91]
          - [4, [4], [5], 72]
          - [4, [5], [0], 69]
          - [4, [5], [8, 10], 71]
          - [4, [6], [0], 141]
          - [4, [6], [8, 10], 143]
          - [4, [8], [8, 10], 640]
          - [4, [8], [0], 638]
          - [4, [0], [8], 144]
          - [4, [1], [8], 52]
          - [4, [10], [8, 10], 640]
          - [4, [10], [0], 638]
          - [4, [0], [10], 144]
          - [4, [1], [10], 52]
        data_payload_bytes: 32
)YAML";

inline constexpr const char kLpddr5ConfigYaml[] = R"YAML(
frontend:
  impl: External
  clock_ratio: 1
memory_system:
  impl: GenericDRAM
  clock_ratio: 1
  channel_mapper:
    impl: CacheLineInterleave
    interleave_bits: 0
  controllers:
    - impl: LPDDR5
      wr_low_watermark: 0.2
      wr_high_watermark: 0.8
      read_buffer_size: 32
      write_buffer_size: 32
      priority_buffer_size: 1568
      wck_sync_mode: need_sync
      scheduler:
        impl: FRFCFS
      refresh_manager:
        impl: AllBank
        scatter_interval: 0
        debug: false
        scope: ""
      row_policy:
        impl: Open
      addr_mapper:
        impl: RoBaRaCoCh
      dram:
        impl: LPDDR5
        org:
          dq: 16
          count: [1, 1, 4, 4, 65536, 1024]
        timing: [6400, 2, 4, 17, 15, 15, 17, 34, 49, 28, 6, 9, 2, 2, 4, 2, 4, 4, 4, 5, 10, 16, 224, 112, 3124, 390, 1, 0, 8, 2, 1250, 72, 6]
        command_cycles: [1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1]
        command_slot_cycles: 1
        channel_width: 16
        read_latency: 19
        timing_constraints:
          - [0, [6, 8], [6, 8], 2]
          - [0, [7, 9], [7, 9], 2]
          - [3, [4], [6, 8], 0]
          - [3, [5], [7, 9], 0]
          - [1, [6, 8], [6, 8], 2]
          - [1, [7, 9], [7, 9], 2]
          - [1, [6, 8], [7, 9], 12]
          - [1, [7, 9], [6, 8], 16]
          - [1, [6, 8], [6, 8], 4, 1, true]
          - [1, [6, 8], [7, 9], 12, 1, true]
          - [1, [7, 9], [6, 8], 2, 1, true]
          - [1, [7, 9], [7, 9], 3, 1, true]
          - [1, [6, 8], [4, 5], 20, 1, true]
          - [1, [7, 9], [4, 5], 12, 1, true]
          - [1, [6, 8], [3], 6]
          - [1, [7, 9], [3], 40]
          - [1, [1], [1, 11], 4]
          - [1, [1, 11], [1, 11], 16, 4, false, 0]
          - [1, [1], [3], 34]
          - [1, [3], [1], 17]
          - [1, [2, 3], [2, 3], 2]
          - [1, [1], [10], 49]
          - [1, [2], [10], 15]
          - [1, [3], [10, 11], 17]
          - [1, [8], [10], 21]
          - [1, [9], [10], 55]
          - [1, [10], [1], 224]
          - [1, [10], [2, 3, 10, 11], 224]
          - [1, [11], [11], 72]
          - [1, [11], [10], 112]
          - [1, [11], [1], 6]
          - [2, [6, 8], [6, 8], 4]
          - [2, [7, 9], [7, 9], 4]
          - [2, [6, 8], [7, 9], 14]
          - [2, [7, 9], [6, 8], 23]
          - [2, [1], [1], 4]
          - [3, [1], [1], 49]
          - [3, [1], [6, 7, 8, 9], 15]
          - [3, [1], [2], 34]
          - [3, [2], [1], 15]
          - [3, [6], [2], 6]
          - [3, [7], [2], 40]
          - [3, [8], [1], 21]
          - [3, [9], [1], 55]
          - [3, [11], [1], 112]
          - [3, [1], [11], 49]
          - [3, [2], [11], 15]
          - [3, [8], [11], 21]
          - [3, [9], [11], 55]
        bank_targets:
          - [11, pair, 2, 2]
)YAML";

inline constexpr const char kDdr4ConfigYaml[] = R"YAML(
frontend:
  impl: External
  clock_ratio: 1
memory_system:
  impl: GenericDRAM
  clock_ratio: 1
  channel_mapper:
    impl: CacheLineInterleave
    interleave_bits: 0
  controllers:
    - impl: GenericDDR
      wr_low_watermark: 0.2
      wr_high_watermark: 0.8
      read_buffer_size: 32
      write_buffer_size: 32
      priority_buffer_size: 1568
      scheduler:
        impl: FRFCFS
      refresh_manager:
        impl: AllBank
        scatter_interval: 0
        debug: false
        scope: ""
      row_policy:
        impl: Open
      addr_mapper:
        impl: RoBaRaCoCh
      dram:
        impl: DDR4
        org:
          dq: 16
          count: [1, 1, 2, 4, 65536, 1024]
        timing: [1600, 4, 10, 10, 10, 28, 38, 12, 6, 9, 4, 5, 5, 6, 2, 6, 28, 280, 6240, 2, 1250]
        command_cycles: [1, 1, 1, 1, 1, 1, 1, 1]
        command_slot_cycles: 1
        channel_width: 64
        read_latency: 14
        timing_constraints:
          - [0, [3, 5], [3, 5], 4]
          - [0, [4, 6], [4, 6], 4]
          - [1, [3, 5], [3, 5], 4]
          - [1, [4, 6], [4, 6], 4]
          - [1, [3, 5], [4, 6], 7]
          - [1, [4, 6], [3, 5], 15]
          - [1, [3, 5], [3, 4, 5, 6], 6, 1, true]
          - [1, [4, 6], [3, 5], 5, 1, true]
          - [1, [3, 5], [2], 6]
          - [1, [4, 6], [2], 25]
          - [1, [0], [0], 5]
          - [1, [0], [0], 28, 4]
          - [1, [0], [2], 28]
          - [1, [2], [0], 10]
          - [1, [0], [7], 38]
          - [1, [1, 2], [7], 10]
          - [1, [5], [7], 16]
          - [1, [6], [7], 35]
          - [1, [7], [0, 2], 280]
          - [2, [3, 5], [3, 5], 5]
          - [2, [4, 6], [4, 6], 5]
          - [2, [4, 6], [3, 5], 19]
          - [2, [0], [0], 6]
          - [3, [0], [0], 38]
          - [3, [0], [3, 4, 5, 6], 10]
          - [3, [0], [1], 28]
          - [3, [1], [0], 10]
          - [3, [3], [1], 6]
          - [3, [4], [1], 25]
          - [3, [5], [0], 16]
          - [3, [6], [0], 35]
)YAML";

#endif  // VORTEX_DRAM_CONFIGS_H