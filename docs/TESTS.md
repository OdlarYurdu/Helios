# Tests: what they cover and what they do not

Every push runs all the tests on GitHub Actions
([`.github/workflows/build.yml`](../.github/workflows/build.yml),
[`windows.yml`](../.github/workflows/windows.yml)):

| Job | What it runs |
|---|---|
| `linux` | Core, console, simulator and tests (Release); results kept as `test-results-linux` (JUnit XML). Then the tool chain: four scripted tests on the simulator (nominal; heartbeat lost in MAINSTAGE; a 10 s burn the LT-06 LOX level limit aborts; LOX pump overspeed, the ST-12 limit aborts), SD log → decoder → report, and the report must say what happened; the viewer's numbers (`--json`) must agree with the report's on every log (`tools/ci/viewer_crosscheck.py`); the console replays the second SD log, must find the abort, and saves a picture after it (`tools/ci/sim_toolchain.sh`); reports and pictures kept as `sim-reports` |
| `core-only` | Core and tests without Qt, as the Teensy builds it |
| `sanitizers` | Every test again with AddressSanitizer + UndefinedBehaviorSanitizer (out of bounds, use after free, leaks, overflow); any finding fails the job. Results: `test-results-sanitizers` |
| `firmware` | The Teensy 4.1 firmware and the bench firmware (PlatformIO). Built, not run. Memory table in the job summary (`tools/ci/teensy_memory.py`); fails when less than 32 KB of RAM1 is left for the stack |
| `static-analysis` | clang-tidy 18 (pinned, so a newer version's new checks cannot fail unchanged code) on `common/src`, `firmware/drivers` and the log decoder, and (after a build with Qt) on the console, the log viewer, the simulator and its stand model; every finding an error. Checks, and the reason for each one left out: [`.clang-tidy`](../.clang-tidy) |
| `fuzz` | libFuzzer (clang 18, with ASan + UBSan) on the three decoders of outside bytes: link datagrams, the limits file (starting from `config/helios1-limits.txt`), the SD log; 60 s each. A crash, sanitizer finding or hang fails the job and keeps the input as `fuzz-findings` |
| `windows` | Console, decoder and simulator on Windows, the same tests, and the release zip |

The `linux` job also runs `python3 tools/docgen/test_map.py --check`: it fails
when an abort reason has no test of its own, when README / HANDOFF give a
different test count from the sources, when HANDOFF, the review request or
the newest CHANGELOG release give another version than `CMakeLists.txt`,
when PROTOCOL.md, SDLOG.md or `scripted_run.py` give another protocol or log
format number than the code, or when this page is out of date.

## Run them yourself

```bash
cmake -S . -B build -DHELIOS_BUILD_GUI=OFF && cmake --build build -j
ctest --test-dir build --output-on-failure      # 10 programs (13 with the console: drop -DHELIOS_BUILD_GUI=OFF)
ctest --test-dir build -R fw_test_sensors -V    # one program, every test name
# the CI sanitizer build:
cmake -S . -B build-asan -DHELIOS_BUILD_GUI=OFF -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-asan -j && ctest --test-dir build-asan --output-on-failure
# libFuzzer on the decoders (clang; the CI job "fuzz" runs each for 60 s):
cmake -S . -B build-fuzz -DHELIOS_FUZZ=ON -DHELIOS_BUILD_GUI=OFF -DCMAKE_CXX_COMPILER=clang++
cmake --build build-fuzz -j --target helios_fuzz_link helios_fuzz_limits helios_fuzz_log
mkdir -p corpus && cp config/helios1-limits.txt corpus/
build-fuzz/helios_fuzz_limits corpus -max_len=40000 -max_total_time=300
```

## What the tests show

* **The sequence and its safety logic** (`common/`) run in a closed loop with
  a model of the stand ([`tests/plant/`](../tests/plant/plant.h)): the PCU's
  outputs drive the model, the model's readings go back to the PCU, 1 ms per
  step. Every abort reason is made to happen, and the test checks the reason,
  the state it ends in and, where it matters, that the igniter and the main
  valves never opened and that the LOX main closes first.
* **The firmware drivers** (`firmware/drivers/`) run against fake chips
  ([`firmware/test/fake_chips.h`](../firmware/test/fake_chips.h)) that answer
  like the datasheets: register writes, frames, CRC, missing and reset chips,
  DMA timing, the watchdog's kick rule.
* **Every decoder of outside bytes** (link datagrams, the limits file, the
  SD log) takes mutated and random input without a crash or out-of-bounds
  read: fixed-seed mutation runs in the normal tests (under ASan/UBSan in CI)
  and libFuzzer in the CI job *fuzz*
  ([`tests/fuzz_targets.h`](../tests/fuzz_targets.h)). The first libFuzzer
  run found a one-byte write before a buffer for the key `redline.states`.
* **The same C++ files** run on the PC and on the Teensy: the core has no
  Qt and no heap, and the `core-only` and `firmware` jobs build it both ways.

## What they do not show

The tests check the software against **our understanding** of the hardware.
They cannot find a wrong understanding. Still to be shown on the bench and
the stand ([OPEN_ITEMS.md](OPEN_ITEMS.md)):

* **Real chips and wiring**: the fakes follow the datasheets, so a mistake
  in reading a datasheet is in both. Pin map, SPI modes, CONVST rate, I2C
  addresses: open item 5, checked with the bench firmware
  ([firmware/BENCH.md](../firmware/BENCH.md)) and recorded in a copy of
  [firmware/BENCH_LOG.md](../firmware/BENCH_LOG.md).
* **Timing on the Teensy**: the 1 kHz loop, DMA and interrupts are modelled,
  not measured. The firmware is built in CI but never run there.
* **Analog front end**: noise, ground loops, EMI from the VESCs, filter
  corners, sensor accuracy.
* **Real numbers**: the stand model is a first-order model tuned to the
  design point (pump curves, tank and line volumes, chill-down). PLACEHOLDER
  limits pass the tests because the model was built from the same design
  numbers; they still need the owners' values (open items 1, 2, 4).
* **The console** (`gui/`): built in CI on Linux and Windows, not started
  there. Automated tests cover its link (heartbeat, whose packets count), its
  recorder, and what the plot, the abort panel and the flow diagram do with
  dead sensors; the rest of the screens is tried by hand against the
  simulator ([PCU_SIM.md](PCU_SIM.md)).

Each safety requirement with its source, code, tests and the bench or stand
check that still has to show it: [TRACEABILITY.md](TRACEABILITY.md).

A green CI means the software does what it was written to do and nothing
regressed. It does not mean the stand is ready for a hot fire.

<!-- generated by tools/docgen/test_map.py: do not edit below -->

## Programs

**371 tests in 13 programs.**

| ctest name | Source | Tests | What it covers |
|---|---|---|---|
| `helios_tests` | [`tests/test_main.cpp`](../tests/test_main.cpp) | 109 | Sequencer in a closed loop with the stand model: 3 s and 10 s burns, every abort reason, voting of redundant sensors, switch interlocks, pumps, TVC, pre-charge and contactors, output stage. |
| `helios_link_log_tests` | [`tests/test_link_log.cpp`](../tests/test_link_log.cpp) | 35 | `PcuRuntime` over the link: heartbeat, repeated datagrams, telemetry, limits pages, actuator health; SD log writer and reader (full ring, corrupt and cut records, old formats). |
| `helios_limits_tests` | [`tests/test_limits.cpp`](../tests/test_limits.cpp) | 36 | Settings file: parser, one error per line, round trip, comma-decimal locale, BOM, CRC, refused values, bypass, gauge / absolute, burn estimate, lock once armed. |
| `helios_recorder_tests` | [`tests/test_recorder.cpp`](../tests/test_recorder.cpp) | 12 | Console recorder (built with the console, needs Qt): every packet to a file, SAFE included; a TEST file from leaving SAFE to 10 s after SAFE again; a new SAFE file every hour; on the disk within a second (fsync); event log file; a folder that cannot be written; a full disk reported and retried; a PC clock set back; a file never overwritten. |
| `helios_console_link_tests` | [`tests/test_console_link.cpp`](../tests/test_console_link.cpp) | 5 | The console's link (built with the console, needs Qt) against a small PCU on the loopback: the heartbeat goes on while the window is busy, stops when it hangs for 1 s, only the PCU's own packets are taken, the laptop's proxy is not used, a taken port is reported. |
| `helios_viewer_tests` | [`tests/test_viewer_log.cpp`](../tests/test_viewer_log.cpp) | 29 | Log viewer's reader (built with the console, needs Qt): real SD logs from the runtime and the stand model and a real console CSV, read back; the verdict, hot and cold aborts with their channel, a broken sensor wire, a VESC fault, a refused FIRE naming the red checks, near and over a limit with its persistence, a late PCU loop (gaps in SAFE are by design), lost records, a log cut in the middle, a file that is not a log; the console's replay, plot, abort panel and flow diagram on dead sensors. |
| `fw_test_sensors` | [`firmware/test/test_sensors.cpp`](../firmware/test/test_sensors.cpp) | 60 | ADC drivers against fake chips (ADS131M08, ADS1220, AD7606, RTD, thermocouple), front end scaling and health, DMA reads, brown-out and CRC recovery, pin map. |
| `fw_test_actuators` | [`firmware/test/test_actuators.cpp`](../firmware/test/test_actuators.cpp) | 20 | VESC CAN frames, timeouts and faults; servo pulses, slew and feedback; safe state; a full burn through CAN and PWM. |
| `fw_test_io_stage` | [`firmware/test/test_io_stage.cpp`](../firmware/test/test_io_stage.cpp) | 15 | A20 / A21 on I2C: DO_EN, hold for the watchdog latch, lost and reset expander, current read-back, open load. |
| `fw_test_local_io` | [`firmware/test/test_local_io.cpp`](../firmware/test/test_local_io.cpp) | 14 | Teensy pins: DAQ text, pulse speed inputs (spikes, noise, not fitted), pack NTCs, VESC channels. |
| `fw_test_watchdog` | [`firmware/test/test_watchdog.cpp`](../firmware/test/test_watchdog.cpp) | 16 | External watchdog kicking: 1 kHz loop, late loop, hung loop trips U3, slow boot, millis() wrap; when the SD logger may wait for the card, a card that stays busy. |
| `fw_test_lpi2c` | [`firmware/test/test_lpi2c.cpp`](../firmware/test/test_lpi2c.cpp) | 7 | I2C transfers with a time budget (A20 / A21 bus): the Wire command sequence, NACK, a held bus, a transfer that never ends, a pin held low, bus recovery; a tick on a dead bus far below the watchdog. |
| `fw_test_bench` | [`firmware/test/test_bench.cpp`](../firmware/test/test_bench.cpp) | 13 | Bench firmware commands: igniter and contactors locked off, valve and pump time limits, wdt trip. |

## Every abort reason and the tests that assert it

A test counts when it checks `AbortReason::X`, the reason the PCU reports, not only that the stand went safe.

| Abort reason | Tests |
|---|---|
| `Operator` | `operator_abort_in_mainstage_is_hot_abort`, `a_safe_recording_after_an_abort_is_not_an_abort` |
| `HeartbeatLost` | `heartbeat_loss_in_mainstage_is_hot_abort`, `second_console_heartbeats_do_not_keep_the_test_alive`, `heartbeat_loss_when_ready_aborts_cold`, `heartbeat_loss_in_mainstage_hot_abort_is_logged`, `heartbeat_loss_in_mainstage_is_a_hot_abort_with_the_link_lost`, `the_console_csv_tells_the_same_story` |
| `Redline` | `telemetry_round_trip`, `ten_second_burn_with_6_6_litre_tanks_stops_on_lox_level`, `pumps_with_30_percent_less_rise_cannot_reach_pc`, `low_chamber_pressure_trips_floor`, `pump_overspeed_trips`, `lox_tank_overpressure_aborts_cold`, `it36_current_limit_has_a_start_allowance`, `redline_persistence_counts_milliseconds_not_steps`, `tank_overpressure_in_a_burn_closes_he_and_vents`, `log_round_trip_every_record_type`, `redline_states_from_the_file_take_effect`, `file_redline_takes_effect`, `fitted_sensor_still_trips_when_another_is_bypassed`, `burn_estimate_matches_the_simulated_burn`, `lox_pump_overspeed_crosses_its_limit_and_aborts`, `a_low_limit_abort_reads_the_sensor_the_pcu_voted_with` |
| `NoHealthySensor` | `pt04_failure_aborts_no_healthy_sensor`, `no_healthy_chamber_sensor_at_a_start_check_says_so`, `tank_pressure_sensor_lost_in_a_burn_closes_he_and_vents`, `another_sensor_lost_in_a_burn_does_not_vent`, `dead_sensors_on_a_low_limit_abort`, `a_reading_that_is_no_number_is_no_healthy_sensor`, `tt37_not_fitted_aborts_half_a_second_after_arm_by_default`, `tt37_bypass_is_per_sensor` |
| `PrechargeFailed` | `slow_precharge_fails`, `precharge_needs_a_battery` |
| `ContactorFailed` | `contactor_dropping_out_after_precharge_aborts`, `contactor_dropping_out_in_mainstage_is_hot_abort`, `lost_contactor_releases_only_its_own_pump`, `aux_supply_lost_in_a_burn_ramps_the_pumps_down_first`, `aux_supply_lost_before_the_burn_opens_the_contactors`, `contactor_closed_during_the_precharge_aborts`, `contactor_that_never_closes_aborts` |
| `PressurizeTimeout` | `gauge_sensor_set_as_absolute_reads_low` |
| `ChilldownTimeout` | `lox_pump_never_cold_is_chilldown_timeout` |
| `FireCheckFailed` | `fire_check_going_red_in_the_count_aborts`, `a_check_red_at_spark_on_aborts_at_once`, `check_hold_zero_aborts_the_count_at_once` |
| `IgniterNoConfirm` | `igniter_failure_never_opens_mains` |
| `StartPcLow` | `pumps_with_30_percent_less_rise_cannot_reach_pc`, `start_check_at_0_3_s_aborts_when_the_chamber_does_not_light`, `start_check_at_1_0_s_aborts_when_pc_stays_low`, `start_checks_follow_the_limits_file_times` |
| `SafetyChainOpen` | `estop_in_a_burn_releases_the_pumps_instead_of_braking`, `input_stage_lost_in_a_burn_ramps_the_pumps_down`, `estop_during_pressurize` |
| `ArmKeyOff` | `estop_in_a_burn_releases_the_pumps_instead_of_braking`, `arm_key_off_aborts_cold` |
| `ValvesSwitchOff` | `valves_switch_off_aborts_only_once_valves_are_in_use` |
| `IgniterSwitchOff` | `igniter_switch_off_in_terminal_aborts_before_ignition`, `igniter_switch_off_in_ignition_aborts_cold` |
| `OutputStageLost` | `output_stage_lost_aborts_and_blocks_arm`, `output_stage_lost_in_a_burn_releases_the_pumps_and_the_contactors` |
| `SdLogLost` | `sd_log_lost_before_ignition_aborts_cold`, `sd_log_state_reaches_the_sequencer_and_the_console` |
| `VescFault` | `vesc_fault_in_the_count_aborts_cold`, `vesc_fault_in_a_burn_is_hot_abort`, `vesc_offline_blocks_fire_and_aborts`, `unknown_vesc_fault_blocks_fire_but_not_a_burn`, `a_vesc_fault_when_burning_aborts_but_offline_in_safe_is_normal` |

## All tests

**`helios_tests`** (109): `crc32_known_value`, `telemetry_round_trip`, `command_round_trip`, `every_channel_has_a_bus`, `two_sensor_group_voting`, `vote_tolerance_has_a_range_floor`, `vote_tolerance_takes_the_range_of_the_limits_file`, `chamber_pressure_is_the_median_of_three`, `groups_are_consistent`, `nominal_hot_fire_3s`, `plant_refill_restores_tanks`, `nominal_hot_fire_10s`, `model_tanks_have_their_own_size`, `pumps_at_26_krpm_reach_the_design_pressures`, `pump_model_scales_from_the_design_speed`, `ten_second_burn_with_6_6_litre_tanks_stops_on_lox_level`, `pumps_with_30_percent_less_rise_cannot_reach_pc`, `tvc_servos_hold_angle_and_gate_fire`, `stuck_tvc_servo_blocks_fire`, `hold_returns_to_ready`, `heartbeat_loss_in_mainstage_is_hot_abort`, `igniter_failure_never_opens_mains`, `output_stage_lost_aborts_and_blocks_arm`, `output_stage_usable_needs_a20_and_armed_watchdog_latch`, `low_chamber_pressure_trips_floor`, `pump_overspeed_trips`, `each_pump_has_its_own_set_point`, `pump_speed_limits_clear_set_point`, `lox_tank_overpressure_aborts_cold`, `pt04_failure_aborts_no_healthy_sensor`, `broken_wire_blocks_fire_but_group_still_works`, `drifting_pair_member_warns_once`, `it36_current_limit_has_a_start_allowance`, `ft14_is_calculated_and_cross_checked`, `gauge_sensor_set_as_absolute_reads_low`, `an_unfinished_precharge_stops_in_safing`, `slow_precharge_fails`, `contactor_dropping_out_after_precharge_aborts`, `contactor_dropping_out_in_mainstage_is_hot_abort`, `estop_in_a_burn_releases_the_pumps_instead_of_braking`, `input_stage_lost_in_a_burn_ramps_the_pumps_down`, `estop_then_input_stage_lost_keeps_the_pumps_released`, `output_stage_lost_in_a_burn_releases_the_pumps_and_the_contactors`, `lost_contactor_releases_only_its_own_pump`, `switch_interlocks`, `estop_during_pressurize`, `no_heartbeat_blocks_arm`, `operator_abort_in_mainstage_is_hot_abort`, `operator_abort_in_safe_changes_nothing`, `operator_abort_in_safe_closes_the_valves_opened_by_hand`, `no_valve_opens_by_hand_without_a_heartbeat`, `link_loss_in_safe_closes_the_valves_opened_by_hand`, `a_valve_opened_by_hand_closes_by_itself_after_60_s`, `arm_key_off_aborts_cold`, `valves_switch_off_aborts_only_once_valves_are_in_use`, `igniter_switch_off_in_terminal_aborts_before_ignition`, `fire_check_going_red_in_the_count_aborts`, `a_short_check_dip_in_the_count_does_not_abort`, `a_check_red_at_spark_on_aborts_at_once`, `check_hold_zero_aborts_the_count_at_once`, `lox_pump_never_cold_is_chilldown_timeout`, `start_check_at_0_3_s_aborts_when_the_chamber_does_not_light`, `start_check_at_1_0_s_aborts_when_pc_stays_low`, `start_checks_follow_the_limits_file_times`, `shutdown_ramps_pumps_down_then_purges_once_they_stop`, `shutdown_times_out_when_the_pump_speed_never_falls`, `shutdown_and_purge_follow_the_limits_file_times`, `start_to_shutdown_on_one_tick_closes_lox_main_on_that_tick`, `shutdown_keeps_the_fuel_lag_when_the_pumps_already_read_stopped`, `arm_refused_without_sd_log`, `sd_log_lost_before_ignition_aborts_cold`, `sd_log_lost_after_ignition_does_not_abort`, `vesc_fault_blocks_fire_before_the_count`, `vesc_fault_in_the_count_aborts_cold`, `vesc_fault_in_a_burn_is_hot_abort`, `redline_persistence_counts_milliseconds_not_steps`, `vesc_offline_blocks_fire_and_aborts`, `tank_overpressure_in_a_burn_closes_he_and_vents`, `tank_overpressure_in_shutdown_vents_after_a_normal_burn`, `tank_overpressure_in_purge_vents`, `no_healthy_chamber_sensor_at_a_start_check_says_so`, `a_whole_bank_failing_drops_no_event`, `a_dead_speed_sensor_is_dropped_and_the_burn_goes_on`, `two_dead_speed_sensors_are_not_dropped`, `a_nominal_burn_drops_no_speed_sensor`, `the_count_and_the_burn_run_through_the_millis_wraps`, `unknown_vesc_fault_blocks_fire_but_not_a_burn`, `aux_supply_lost_in_a_burn_ramps_the_pumps_down_first`, `aux_supply_lost_before_the_burn_opens_the_contactors`, `welded_contactor_is_reported_and_blocks_arm`, `contactor_closed_during_the_precharge_aborts`, `a_nominal_burn_reports_no_stuck_contactor`, `tank_pressure_sensor_lost_in_a_burn_closes_he_and_vents`, `tank_pressure_sensor_lost_in_shutdown_vents`, `another_sensor_lost_in_a_burn_does_not_vent`, `arm_gives_a_dropped_speed_sensor_a_new_chance`, `fire_checks_at_their_limits`, `every_abort_sensor_is_needed_for_fire`, `lox_main_opens_after_the_fuel_lead`, `igniter_switch_off_in_ignition_aborts_cold`, `dead_sensors_on_a_low_limit_abort`, `a_reading_that_is_no_number_is_no_healthy_sensor`, `short_limit_crossings_do_not_add_up`, `exactly_at_a_low_limit_does_not_trip`, `contactor_that_never_closes_aborts`, `precharge_overlaps_the_contactor`, `pressurize_waits_for_the_precharge`, `precharge_needs_a_battery`, `safe_is_refused_until_the_contactors_open`.

**`helios_link_log_tests`** (35): `log_round_trip_every_record_type`, `log_full_ring_drops_and_reports_overrun`, `log_reader_skips_corrupt_record_and_resyncs`, `log_reader_rejects_stale_records_from_another_session`, `log_reader_waits_for_a_cut_record`, `no_telemetry_before_the_ground_station_is_heard`, `sender_restart_is_told_from_the_wrap_and_reordering`, `bad_packets_are_dropped_without_answer`, `sd_log_state_reaches_the_sequencer_and_the_console`, `arm_needs_heartbeat_through_the_link`, `repeated_command_datagram_runs_once`, `old_command_played_back_later_is_refused`, `token_needed_to_start_not_to_stop`, `token_follows_a_pcu_restart_the_console_did_not_see`, `token_follows_an_early_pcu_restart_after_one_refusal`, `token_tracker_edges`, `second_console_heartbeats_do_not_keep_the_test_alive`, `second_console_is_refused_its_abort_runs_it_takes_over_after_safing`, `heartbeat_gap_under_timeout_does_not_abort`, `heartbeat_loss_when_ready_aborts_cold`, `heartbeat_loss_in_mainstage_hot_abort_is_logged`, `whole_run_is_the_same_across_the_clock_wraps`, `heartbeat_loss_is_the_same_across_the_clock_wraps`, `safe_logging_is_decimated_hot_logging_is_full_rate`, `send_failures_are_counted_not_fatal`, `limits_pages_fit_a_packet_and_put_the_limits_back_together`, `limits_assembler_starts_over_when_the_limits_change`, `pcu_sends_its_limits_and_logs_them`, `bypassed_limit_reaches_console_and_log`, `actuator_health_reaches_telemetry_and_log`, `simulated_vesc_and_servo_faults_are_reported`, `log_reader_refuses_other_formats`, `fuzz_link_decoders_take_any_bytes`, `fuzz_junk_datagrams_leave_the_pcu_in_safe`, `fuzz_log_reader_takes_any_bytes`.

**`helios_limits_tests`** (36): `built_in_file_round_trip`, `every_setting_round_trips_through_the_file`, `near_limit_not_inside_the_nominal_band`, `state_lists_and_addresses`, `nominal_bands_fit_and_a_good_burn_stays_inside`, `redline_states_from_the_file_take_effect`, `committed_example_file_matches_built_in`, `comma_decimal_locale_reads_the_same_file`, `hex_numbers_are_refused`, `byte_order_mark_from_windows_notepad_is_accepted`, `a_key_too_long_for_the_message_is_cut_to_fit`, `values_the_hardware_cannot_follow_are_refused`, `redline_that_ambient_pressure_hides_is_refused`, `every_redline_has_a_unique_key`, `values_from_the_file_are_used`, `each_error_is_reported_with_its_line`, `too_long_file_or_line`, `crc_changes_with_any_edit`, `arm_refused_without_good_limits`, `limits_locked_once_armed`, `file_pump_speed_reaches_the_pumps`, `file_redline_takes_effect`, `zero_pump_ramp_down_never_commands_nan`, `no_bypass_unless_the_file_says_so`, `bypass_round_trips_through_the_file`, `tt37_not_fitted_aborts_half_a_second_after_arm_by_default`, `tt37_bypass_lets_a_full_test_run`, `tt37_bypass_is_per_sensor`, `fitted_sensor_still_trips_when_another_is_bypassed`, `bypass_is_reported_at_boot_and_at_every_arm`, `pressure_reference_converts_to_the_channel_unit`, `absolute_transmitters_run_like_gauge_ones`, `burn_estimate_matches_the_simulated_burn`, `bigger_tanks_in_the_file_clear_the_warning`, `burn_estimate_needs_good_level_sensors`, `fuzz_limits_parser_takes_any_text`.

**`helios_recorder_tests`** (12): `safe_is_recorded_from_the_first_packet`, `a_test_gets_its_own_file_kept_10_s_after_safe`, `leaving_safe_again_within_10_s_stays_in_the_same_test_file`, `a_long_safe_gets_a_new_file_every_hour`, `rows_reach_the_disk_within_a_second`, `the_event_log_goes_to_a_text_file_at_once`, `an_event_log_that_cannot_be_written_is_reported_once`, `a_folder_that_cannot_be_written_is_reported`, `a_clock_set_back_does_not_keep_the_test_file_open`, `a_file_is_never_overwritten`, `a_full_disk_is_reported_and_recording_starts_again`, `a_disk_full_before_the_header_opens_no_file`.

**`helios_console_link_tests`** (5): `heartbeat_goes_on_while_the_window_is_busy`, `heartbeat_stops_when_the_window_hangs`, `only_the_pcu_is_listened_to`, `the_laptops_proxy_is_not_used`, `a_taken_port_is_reported`.

**`helios_viewer_tests`** (29): `a_nominal_burn_reads_as_completed_with_no_problems`, `heartbeat_loss_in_mainstage_is_a_hot_abort_with_the_link_lost`, `lox_pump_overspeed_crosses_its_limit_and_aborts`, `a_broken_pt04_wire_is_a_sensor_fault_and_the_reason_to_abort`, `a_vesc_fault_when_burning_aborts_but_offline_in_safe_is_normal`, `a_refused_fire_names_what_was_red`, `gaps_in_safe_are_by_design_gaps_outside_safe_are_a_late_loop`, `channel_means_are_over_time_not_over_samples`, `the_same_refusal_again_and_again_is_one_problem`, `a_welded_contactor_is_a_critical_problem`, `a_full_ram_ring_is_reported_as_lost_records`, `near_and_over_an_abort_limit_with_its_persistence`, `two_short_crossings_close_together_are_not_an_abort`, `a_value_shaking_around_a_limit_is_one_problem_not_one_per_swing`, `the_sample_that_trips_an_abort_counts_though_logged_in_the_next_state`, `lost_records_are_one_problem_not_a_late_loop`, `a_low_limit_abort_reads_the_sensor_the_pcu_voted_with`, `a_csv_that_misses_start_still_finds_t0_and_the_burn`, `the_console_csv_tells_the_same_story`, `every_quick_set_plots_real_series_and_a_command_shares_its_sensor_unit`, `a_safe_recording_after_an_abort_is_not_an_abort`, `a_log_cut_in_the_middle_says_where_it_ends`, `the_console_csv_has_the_actuator_health`, `replay_shows_the_limits_the_log_was_made_with`, `the_abort_panel_names_the_limit_that_was_broken`, `the_schematic_does_not_draw_dead_sensors_as_zero`, `a_plot_survives_a_value_that_is_no_number`, `a_file_that_is_not_a_log_is_refused_with_a_reason`, `a_plot_shows_the_state_behind_its_lines`.

**`fw_test_sensors`** (60): `crc16_ccitt_check_value`, `ads_begin_writes_mode_clock_gain`, `ads_reads_signed_samples_and_scales_volts`, `ads_drops_frame_with_bad_crc`, `ads_missing_chip_is_reported`, `ads_wrong_id_is_reported`, `ads_notices_unexpected_reset`, `ads_dataready_is_active_low`, `rtd_callendar_van_dusen`, `rtd_reads_lox_temperature`, `rtd_open_sensor_then_recovers`, `rtd_short_and_missing_chip`, `tc_decode`, `tc_reads_throat_temperature`, `tc_faults`, `ads1220_setup_and_bridge_reading`, `ads1220_missing_or_reset_chip`, `ad7606_frames_through_the_ring`, `pin_map_is_unique_and_convst_has_a_pwm`, `frontend_maps_channels_from_daq_text`, `frontend_configures_and_syncs_all_chips`, `frontend_fills_engineering_values`, `frontend_slow_chips_wait_for_the_first_conversion`, `frontend_drops_unsettled_samples_after_a_sync`, `frontend_missing_chips_are_not_fitted`, `frontend_loop_broken_and_short`, `frontend_ratiometric`, `frontend_ratiometric_follows_the_reference`, `frontend_adc_clock_lost_goes_stale`, `frontend_hall_current_sensors`, `frontend_battery_voltage`, `frontend_ntc`, `frontend_tvc_feedback_pot`, `frontend_lp06_point_levels`, `frontend_full_scale_fits_the_adc`, `frontend_dynamic_rms`, `frontend_dynamic_rms_slides_in_10_ms_steps`, `frontend_iepe_bias_read_back`, `frontend_load_cells`, `frontend_stale_when_adc_stops_and_recovers_after_reset`, `frontend_crc_errors_do_not_reach_the_sequencer`, `frontend_rtd_tc_faults`, `frontend_not_fitted`, `sequencer_sees_sensor_health_from_spi_layer`, `dma_reads_all_boards_in_one_burst_per_drdy`, `dma_backup_drdy_line_keeps_it_running`, `dma_both_drdy_lines_dead_loop_reads_on_its_own`, `dma_edge_newer_than_the_loop_clock_is_not_a_stall`, `dma_drdy_lines_dead_for_an_hour_loop_keeps_reading`, `dma_drdy_while_the_bus_is_released_gives_one_burst`, `dma_drdy_during_a_slow_transfer_is_late_not_lost`, `dma_interrupt_lost_does_not_hold_the_loop`, `dma_interrupt_lost_inside_a_slow_read_gives_no_zero`, `dma_missing_board`, `dma_ring_overflow_is_counted_and_recovers`, `dma_board_brownout_recovers`, `dma_crc_error_dropped`, `sensor_conditioning_from_the_limits_file`, `sensor_layer_is_the_same_across_the_clock_wraps`, `dma_reads_are_the_same_across_the_clock_wraps`.

**`fw_test_actuators`** (20): `vesc_set_rpm_frame`, `vesc_set_current_frame`, `vesc_fault_poll_frame`, `vesc_decodes_status_frames`, `vesc_status4_and_status5_go_stale_on_their_own`, `vesc_command_stream_and_timeout`, `can_drop_flag_clears_when_the_bus_takes_frames_again`, `vesc_fault_poll_round_trip`, `vesc_fault_poll_without_an_answer_is_unknown`, `servo_pulse_mapping_and_limits`, `servo_slew_and_disable`, `servo_feedback_fault`, `actuators_safe_state`, `actuators_full_burn_through_can_and_pwm`, `burn_through_can_and_pwm_is_the_same_across_the_ms_wrap`, `can_hub_shares_one_bus`, `actuators_report_faults_without_aborting`, `actuators_main_valve_mismatch`, `actuators_servo_valve_option`, `actuator_config_from_the_limits_file`.

**`fw_test_io_stage`** (15): `ads7828_channel_select`, `output_stage_starts_off_then_enables`, `output_stage_hold_for_watchdog_latch`, `output_stage_hold_while_lost_stays_low_after_release`, `output_stage_missing_keeps_do_en_low_and_retries`, `output_stage_lost_mid_run_drops_do_en`, `output_stage_lost_stays_off_for_the_retry_time`, `output_stage_keeps_its_outputs_without_a_current_read_back_chip`, `output_stage_lost_is_seen_with_a_read_back_chip_dead`, `output_stage_expander_reset_is_reported`, `output_stage_current_read_back`, `output_stage_no_open_load_without_supply_or_drive`, `output_stage_open_load_waits_for_the_settle_time_after_switch_on`, `input_stage_reads_on_interrupt_and_poll`, `io_stages_are_the_same_across_the_ms_wrap`.

**`fw_test_local_io`** (14): `local_parse_daq`, `local_vesc_channels`, `local_vesc_channels_need_their_own_status_frames`, `local_pulse_speed`, `local_pulse_edge_newer_than_the_loop_clock_is_moving`, `local_pulse_spike_is_ignored`, `local_pulse_restart_after_the_us_clock_wraps`, `local_pulse_speed_is_the_same_across_the_clock_wraps`, `local_pulse_noise_on_a_stopped_pump`, `local_unwired_pulse_inputs_are_not_fitted`, `local_tt37_pack_ntcs`, `local_inputs_and_spi_channels_untouched`, `local_inputs_let_arm_through`, `local_io_calibration_from_the_limits_file`.

**`fw_test_watchdog`** (16): `sd_logger_waits_only_with_every_output_off`, `sd_card_busy_without_end_has_failed`, `begin_drives_line_low_and_no_edges_before`, `one_khz_loop_keeps_u3_enabled`, `two_ticks_in_one_millisecond_give_one_edge`, `late_loop_is_counted_but_does_not_trip`, `hung_loop_trips_u3`, `slow_boot_with_do_en_low_does_not_trip`, `forty_ms_stall_does_not_trip`, `stop_ends_kicking_for_good`, `pause_trips_u3_and_resume_is_not_late`, `millis_wrap_is_not_a_gap`, `watchdog_margin_counts_from_the_last_falling_edge`, `loop_timing_reports_the_worst_times_once_per_period`, `watchdog_kick_is_the_same_across_the_ms_wrap`, `reset_cause_names_power_on_crash_watchdog_and_overheating`.

**`fw_test_lpi2c`** (7): `lpi2c_sends_the_wire_command_sequence`, `lpi2c_nack_queues_a_stop_without_a_recovery`, `lpi2c_busy_bus_gives_up_within_the_idle_budget`, `lpi2c_transfer_that_never_ends_gives_up_within_the_budget`, `lpi2c_pin_low_flag_fails_at_once`, `lpi2c_refuses_transfers_longer_than_its_buffers`, `lpi2c_dead_bus_tick_stays_far_below_the_watchdog`.

**`fw_test_bench`** (13): `igniter_and_contactors_are_locked_off`, `valve_on_reaches_the_driver_and_times_out`, `output_off_and_power_note`, `empty_line_and_stop_switch_everything_off`, `pump_speed_and_time_limits`, `pump_and_its_precharge_relay_never_on_together`, `servo_angle_limit_and_release`, `read_watch_and_inputs`, `status_shows_chips_card_and_limits`, `wdt_trip_holds_kicks_until_the_latch_trips`, `wdt_trip_fails_without_a_trip_and_needs_a20_a21`, `wdt_trip_gives_no_result_when_a21_is_lost`, `line_reader_handles_cr_lf_and_backspace`.

<!-- end of generated part -->
