# Safety requirements: source → code → test → hardware check

Each safety requirement the PCU software implements, where it comes from,
where the code is, which PC tests show it, and which bench or stand check
shows it on real hardware. For an independent reviewer: start here, then
read the code and the tests named.

* **Source**: ELEC-001 = HEL1-ELEC-001 Rev A
  ([archived copy](electronics/original/HEL1-ELEC-001_RevA_EN.md): §8 sequence
  and §9 safety layers are still in force), ELEC-002 = HEL1-ELEC-002
  ([Rev A](electronics/original/HEL1-ELEC-002_RevA_EN.md), and
  [Rev C.4](electronics/HEL1-ELEC-002_RevC4_EN.md) for the sections it
  replaces), Memo = "Electronics: sensors and communication" (15 Nov,
  [sensors/original/](sensors/original/)). Where the documents say nothing
  the code made a choice: those are listed in [SEQUENCE.md](SEQUENCE.md)
  *Assumptions* and marked **A1…A9** here.
* **PC tests**: names from [TESTS.md](TESTS.md). `tools/docgen/test_map.py
  --check` (CI) fails if a test named here no longer exists.
* **Hardware**: the step of [firmware/BENCH_LOG.md](../firmware/BENCH_LOG.md),
  or *Stand* for a check that needs the stand. **Nothing in this column has
  been done yet**: the hardware is not built ([OPEN_ITEMS.md](OPEN_ITEMS.md)).

## Sequence

| ID | Requirement | Source | Code | PC tests | Hardware |
|---|---|---|---|---|---|
| R-01 | States S0 SAFE … S11 SAFING in order; each state sets its outputs; a timeout per waiting state | ELEC-001 §8 | `Sequencer::step` ([sequencer.cpp](../common/src/sequencer.cpp)), states in `types.h` | `nominal_hot_fire_3s`, `nominal_hot_fire_10s`, `hold_returns_to_ready` | Stand: dry run without propellant, every state seen in the console and the SD log |
| R-02 | ARM only with a good settings file on the SD card (no card = no ARM); settings frozen once ARMED; values the hardware cannot follow are refused | ELEC-001 §6 | `parseLimits` ([limits.cpp](../common/src/limits.cpp)), `Sequencer::command` | `arm_refused_without_good_limits`, `limits_locked_once_armed`, `values_the_hardware_cannot_follow_are_refused`, `each_error_is_reported_with_its_line` | Bench 1e |
| R-03 | Pre-charge per motor channel: bus ≥ 90 % within 2 s, then K closes and its aux contact must follow within 200 ms; aux watched until SAFING; a pre-charge unfinished at an abort stops in SAFING (K never closes) | ELEC-002 §4.3 | `Sequencer` pre-charge ([sequencer.cpp](../common/src/sequencer.cpp)) | `slow_precharge_fails`, `an_unfinished_precharge_stops_in_safing`, `contactor_dropping_out_after_precharge_aborts`, `contactor_dropping_out_in_mainstage_is_hot_abort` | Stand: with the packs (the bench has none; `pump_and_its_precharge_relay_never_on_together` covers the bench firmware) |
| R-04 | PRESSURIZE: both tanks in band for 5 s, else SAFING after 60 s. CHILL-DOWN: TT-10 ≤ −170 °C and PT-11 ≥ 3.0 bar(a) for 3 s (A4), else SAFING after 300 s | ELEC-001 §8 | `Sequencer::step` | `gauge_sensor_set_as_absolute_reads_low`, `lox_pump_never_cold_is_chilldown_timeout` | Stand: cold flow |
| R-05 | FIRE only with every go/no-go check green; a check red in TERMINAL for `count.check_hold_ms` (50 ms) aborts, and every check must be green at spark-on (T−1.5 s); HOLD returns to READY | ELEC-001 §8; full check 11 Dec (hold) | `Sequencer::computeChecks`, TERMINAL in `step` | `broken_wire_blocks_fire_but_group_still_works`, `stuck_tvc_servo_blocks_fire`, `tvc_servos_hold_angle_and_gate_fire`, `fire_check_going_red_in_the_count_aborts`, `a_short_check_dip_in_the_count_does_not_abort`, `a_check_red_at_spark_on_aborts_at_once`, `check_hold_zero_aborts_the_count_at_once`, `hold_returns_to_ready` | Stand: dry run, pull one sensor plug in TERMINAL |
| R-06 | Igniter confirmed (IT-35 ≥ 1 A, A2) by T−0.5 s, else SAFING: the mains never open | ELEC-001 §8, A2 | IGNITION in `step` | `igniter_failure_never_opens_mains` | Stand: spark unit on its own, igniter disconnected |
| R-07 | START: fuel main at T0, LOX main T+0.1 s, pumps ramp to the set point by T+0.8 s (at the latest by the second Pc check: the underspeed limits start with MAINSTAGE); Pc > 2 bar at T+0.3 s and ≥ 16 bar(a) at T+1.0 s, else HOT ABORT; the second check at most at T+1.0 s (the 1 s stage) | ELEC-001 §8, A6 | START in `step` (`pcCheck1Ms`, `pcCheck2Ms`) | `start_check_at_0_3_s_aborts_when_the_chamber_does_not_light`, `start_check_at_1_0_s_aborts_when_pc_stays_low`, `start_checks_follow_the_limits_file_times`, `values_the_hardware_cannot_follow_are_refused`, `nominal_hot_fire_3s`, `pumps_with_30_percent_less_rise_cannot_reach_pc` | Hot fire only |
| R-08 | HOT ABORT (START, MAINSTAGE) runs the controlled shutdown: LOX main closes at once, fuel main 0.2 s later; an abort in any other state goes straight to SAFING | ELEC-001 §8 | `Sequencer::abort`, SHUTDOWN in `step` | `nominal_hot_fire_3s`, `heartbeat_loss_in_mainstage_is_hot_abort`, `operator_abort_in_mainstage_is_hot_abort`, `contactor_dropping_out_in_mainstage_is_hot_abort` | Stand: dry run with the mains on air, timing of the ZSC switches in the SD log |
| R-09 | SHUTDOWN: pumps to 0 in 0.4 s, on to PURGE when both are below 1 krpm or after 3 s; PURGE 5 s (A3); SAFING: every valve off, contactors open once the pumps stop (at the latest after `stop.contactor_open_ms`, 5 s) | ELEC-001 §8 | SHUTDOWN, PURGE, SAFING in `step` | `shutdown_ramps_pumps_down_then_purges_once_they_stop`, `shutdown_times_out_when_the_pump_speed_never_falls`, `shutdown_and_purge_follow_the_limits_file_times`, `nominal_hot_fire_3s`, `zero_pump_ramp_down_never_commands_nan` | Stand: dry run |
| R-10 | Operator ABORT is always accepted; in SAFE it changes nothing | ELEC-001 §8 | `Sequencer::command` (`Cmd::Abort`), `PcuRuntime::onDatagram` (never treated as a repeat) | `operator_abort_in_mainstage_is_hot_abort`, `operator_abort_in_safe_changes_nothing`, `repeated_command_datagram_runs_once` | Stand: dry run |

## Operator link

| ID | Requirement | Source | Code | PC tests | Hardware |
|---|---|---|---|---|---|
| R-11 | Console heartbeat at 20 Hz; the PCU aborts 250 ms after the last one (hot abort in a burn); no ARM without a heartbeat | ELEC-002 §6.7, ELEC-001 §6 | `PcuRuntime::heartbeatOk` ([pcu_runtime.cpp](../common/src/pcu_runtime.cpp)), `kHeartbeatMs` ([gui/Link.cpp](../gui/Link.cpp)) | `heartbeat_gap_under_timeout_does_not_abort`, `heartbeat_loss_when_ready_aborts_cold`, `heartbeat_loss_in_mainstage_hot_abort_is_logged`, `heartbeat_loss_in_mainstage_is_hot_abort`, `no_heartbeat_blocks_arm`, `arm_needs_heartbeat_through_the_link` | Stand: pull the fiber in READY; the backup-laptop drill ([CONSOLE.md](CONSOLE.md)) |
| R-12 | Bad packets are dropped without an answer; a repeated command datagram is answered but not run again | [PROTOCOL.md](PROTOCOL.md) | `PcuRuntime::onDatagram` | `bad_packets_are_dropped_without_answer`, `repeated_command_datagram_runs_once`, `no_telemetry_before_the_ground_station_is_heard` | Stand: link check at power-on |

## Hardware safety chain and outputs

| ID | Requirement | Source | Code | PC tests | Hardware |
|---|---|---|---|---|---|
| R-13 | Operator switches: E-stop chain and ARM key abort from ARMED to MAINSTAGE, VALVES from PRESSURIZE, IGNITER in TERMINAL and IGNITION; checkout outputs need the VALVES switch | ELEC-002 §6.5–6.6 | `Sequencer::watchSwitches` | `estop_during_pressurize`, `arm_key_off_aborts_cold`, `valves_switch_off_aborts_only_once_valves_are_in_use`, `igniter_switch_off_in_terminal_aborts_before_ignition`, `switch_interlocks` | Bench 3 (each input); Stand: each switch in a dry run |
| R-14 | Watchdog: the 1 kHz loop kicks U3; a hung loop trips it in 57–69 ms, DO_EN falls and U9 latches every output off until S2 WDT RESET. The worst tick and SD service time go to the SD log every 10 s; a new log file starts only in SAFE | ELEC-002 §6.6, §7.5 step 7, ELEC-001 §9 | [watchdog.cpp](../firmware/drivers/watchdog.cpp), `wdt trip` in [bench.cpp](../firmware/drivers/bench.cpp), [loop_timing.h](../firmware/drivers/loop_timing.h), [sd_logger.cpp](../firmware/src/sd_logger.cpp) | `one_khz_loop_keeps_u3_enabled`, `hung_loop_trips_u3`, `forty_ms_stall_does_not_trip`, `slow_boot_with_do_en_low_does_not_trip`, `millis_wrap_is_not_a_gap`, `wdt_trip_holds_kicks_until_the_latch_trips`, `output_stage_usable_needs_a20_and_armed_watchdog_latch`, `loop_timing_reports_the_worst_times_once_per_period` | **Bench 7a–7c** (scope: 57–69 ms); the `timing:` lines of a long bench run (*sd max* well under 57 ms) |
| R-15 | Output stage lost (A20 not answering, or the latch tripped): DO_EN low, every output off in hardware, abort, ARM refused until it is back | ELEC-002 Rev C.4 §6.4 | [io_stage.cpp](../firmware/drivers/io_stage.cpp), `Sequencer::setOutputStageOk` | `output_stage_lost_aborts_and_blocks_arm`, `output_stage_lost_mid_run_drops_do_en`, `output_stage_missing_keeps_do_en_low_and_retries`, `output_stage_hold_while_lost_stays_low_after_release` | Bench 1f, 4a; Stand: unplug A20's I2C in ARMED |
| R-16 | Bench firmware cannot ARM or fire: igniter and contactors locked off, valves time out, pumps limited to 3 krpm | ELEC-002 §7.5 | [bench.cpp](../firmware/drivers/bench.cpp) | `igniter_and_contactors_are_locked_off`, `valve_on_reaches_the_driver_and_times_out`, `pump_speed_and_time_limits`, `empty_line_and_stop_switch_everything_off` | Bench 4a, 5b |
| R-17 | Pin map as in the wiring schematic | ELEC-002 Rev C.4 §6.3 | [pins.h](../firmware/src/pins.h) | `pin_map_is_unique_and_convst_has_a_pwm` | Bench 0, 1a–1f |

## Abort limits and sensors

| ID | Requirement | Source | Code | PC tests | Hardware |
|---|---|---|---|---|---|
| R-18 | Abort limits per state with a hold time (in ms of PCU time, not loop passes); values, hold times and states from the settings file, which cannot add or remove a limit | ELEC-002 §6.7, [SEQUENCE.md](SEQUENCE.md) | [redlines.cpp](../common/src/redlines.cpp), `Sequencer::watchRedlines` | `low_chamber_pressure_trips_floor`, `redline_persistence_counts_milliseconds_not_steps`, `pump_overspeed_trips`, `lox_tank_overpressure_aborts_cold`, `it36_current_limit_has_a_start_allowance`, `redline_states_from_the_file_take_effect`, `file_redline_takes_effect`, `every_redline_has_a_unique_key` | Numbers: OPEN_ITEMS 1, 2, 10 |
| R-19 | Redundant sensors voted: 3 → median, 2 → mean or the safe side when apart; every unit of an active group failed → abort | Memo §5 | `readGroup` ([redlines.cpp](../common/src/redlines.cpp)), `Sequencer::watchRedlines` | `two_sensor_group_voting`, `chamber_pressure_is_the_median_of_three`, `vote_tolerance_has_a_range_floor`, `pt04_failure_aborts_no_healthy_sensor`, `drifting_pair_member_warns_once` | Stand: pull one unit of a pair, then both, in ARMED |
| R-20 | A sensor's health reaches the sequencer: 4–20 mA broken wire and short, stale ADC, bad CRC frames dropped, chip missing = not fitted | ELEC-002 Rev C.4 §6.2.1 | [sensor_frontend.cpp](../firmware/drivers/sensor_frontend.cpp) | `frontend_loop_broken_and_short`, `frontend_stale_when_adc_stops_and_recovers_after_reset`, `frontend_crc_errors_do_not_reach_the_sequencer`, `sequencer_sees_sensor_health_from_spi_layer`, `frontend_missing_chips_are_not_fitted` | Bench 2b |
| R-21 | A limit can be switched off only for TT-37 (pack NTCs not fitted), and it is shown at link-up, at every ARM and in the log | ELEC-002 Rev C.4 §11 | `parseLimits`, `PcuRuntime` | `no_bypass_unless_the_file_says_so`, `tt37_bypass_is_per_sensor`, `fitted_sensor_still_trips_when_another_is_bypassed`, `bypass_is_reported_at_boot_and_at_every_arm`, `bypassed_limit_reaches_console_and_log` | Bench 1e |
| R-22 | Gauge or absolute per transmitter, converted to the channel's unit | ELEC-002 Rev C.4 §11 | `Sequencer::condition` | `pressure_reference_converts_to_the_channel_unit`, `absolute_transmitters_run_like_gauge_ones`, `gauge_sensor_set_as_absolute_reads_low` | Bench 2a (pressures near 0 bar gauge, 1 bar(a) absolute) |
| R-25 | A pump controller (VESC) fault code, or a VESC offline on CAN (no STATUS frame for 100 ms), blocks FIRE; from TERMINAL on it aborts: cold in TERMINAL / IGNITION, hot in START / MAINSTAGE | ELEC-001 §9 row 13; EL decision 11 Dec (D2); full check 11 Dec (offline) | `Sequencer::setVescFault`, `Sequencer::setVescOffline`, `PcuRuntime::setActuatorHealth`, `check::VescOk` | `vesc_fault_blocks_fire_before_the_count`, `vesc_fault_in_the_count_aborts_cold`, `vesc_fault_in_a_burn_is_hot_abort`, `vesc_offline_blocks_fire_and_aborts`, `actuator_health_reaches_telemetry_and_log` | Bench: VESC on CAN1, a fault forced (supply below its under-voltage limit), then the CAN plug pulled: console lamp red each time; stand dry run |
| R-26 | A tank above its high limit (PT-04, PT-07) in START, MAINSTAGE or SHUTDOWN: He V1 closes at once, both vents open once the mains are closed and stay open through PURGE | ELEC-001 §9 row 16; EL decision 11 Dec (D6) | `Sequencer::watchRedlines` (`tankVent_`), SHUTDOWN and PURGE in `runState` | `tank_overpressure_in_a_burn_closes_he_and_vents`, `tank_overpressure_in_shutdown_vents_after_a_normal_burn`, `lox_tank_overpressure_aborts_cold` | Stand: dry run, a 4–20 mA calibrator on PT-04 above 5 bar in MAINSTAGE; V1 and the vents on the valve test loads |
## Record

| ID | Requirement | Source | Code | PC tests | Hardware |
|---|---|---|---|---|---|
| R-23 | SD log: every 1 ms sample when not SAFE, each command with the sender's address and result, the settings in use; a CRC per record, a reader that resyncs after damage | ELEC-001 §6, [SDLOG.md](SDLOG.md) | [sdlog.cpp](../common/src/sdlog.cpp) | `log_round_trip_every_record_type`, `safe_logging_is_decimated_hot_logging_is_full_rate`, `log_reader_skips_corrupt_record_and_resyncs`, `log_full_ring_drops_and_reports_overrun`, `pcu_sends_its_limits_and_logs_them` | Bench 1e; Stand: decode the log of each dry run |
| R-24 | No SD card log, no test: ARM refused (NoLog); the log stopping in ARMED … TERMINAL is a cold abort (SdLogLost); from IGNITION on the burn goes on (a hot abort is a transient of its own, the console records 50 Hz) | Team decision 11 Dec (gap G3, option 1) | `Sequencer::setSdLogOk`, `PcuRuntime::setSdOk`, `sdLogOk()` ([sd_logger.cpp](../firmware/src/sd_logger.cpp)) | `arm_refused_without_sd_log`, `sd_log_lost_before_ignition_aborts_cold`, `sd_log_lost_after_ignition_does_not_abort`, `sd_log_state_reaches_the_sequencer_and_the_console` | Bench: no card → ARM refused; pull the card in ARMED → cold abort |

## Gaps

Found while making this table. None is a known wrong behaviour: the code
does what the sources say, but no test or no source shows it.

| # | What | Proposed |
|---|---|---|
| G1 | **Closed.** R-07: the START check at T+0.3 s had no test that made it happen | `start_check_at_0_3_s_aborts_when_the_chamber_does_not_light` (Pc 1.0 and exactly 2.0 bar: StartPcLow at T+0.300 s, controlled shutdown), `start_check_at_1_0_s_aborts_when_pc_stays_low` (2.5 and 15.9 bar: StartPcLow at T+1.000 s), `start_checks_follow_the_limits_file_times` |
| G2 | **Closed.** R-09: no test checked the times of SHUTDOWN and PURGE | `shutdown_ramps_pumps_down_then_purges_once_they_stop` (half speed at 0.2 s, zero at 0.4 s, PURGE once the pumps read stopped, vents only, 5.000 s), `shutdown_times_out_when_the_pump_speed_never_falls` (PURGE at 3.000 s, contactors open 5.000 s into SAFING), `shutdown_and_purge_follow_the_limits_file_times` |
| G3 | **Closed** (team decision, option 1): see R-24. Before, an SD card that failed after ARM only cleared the SdOk flag | No ARM without the log; cold abort if it stops before ignition; the burn goes on after ignition |
| G4 | **Closed** (11 Dec). ELEC-001 Rev A and ELEC-002 Rev A were cited above but were not in the repository | Both are in [electronics/original/](electronics/original/): the Word files as sent, and a copy of the text with a status note under each section (in force, partly, superseded) that links to what replaced it. Reading them against the code gave D1–D9 below |

## Differences from Rev A

Found when the two Rev A documents were added (G4). Here the code differs
from a section of HEL1-ELEC-001 Rev A or HEL1-ELEC-002 Rev A that is still in
force, and no team decision says why. The code does what today's settings
file and [SEQUENCE.md](SEQUENCE.md) say; what is open is whether the team
keeps that (the row then closes as a recorded decision) or wants the Rev A
behaviour back (a code change with a test). **Weight** is the software
side's view, only to order the discussion. **Closed** rows were decided by
electronics on 11 Dec (D2, D6 changed in the code; D4, D5 kept). The same items are in
[OPEN_ITEMS.md](OPEN_ITEMS.md) 17–21.

| # | Rev A says | The code does | Weight | Proposal | Owner |
|---|---|---|---|---|---|
| D1 | ELEC-001 §9 row 11: pump outlet PT-13 / PT-20 above 42 / 36 bar (≈ 1.3 × nominal) for 10 ms → HOT ABORT | No limit on PT-13 / PT-20 (monitor channels). A blocked injector or a main valve that does not open drives the pump towards its shut-off head; the Pc floor (18.2 bar(a)) catches the low chamber pressure only in MAINSTAGE | High | Add both limits (new limit keys: code change and test); values from the pump team at 26 krpm | P3/P4, EL |
| D2 | ELEC-001 §9 row 13: controller fault code or > 180 A → HOT ABORT | Until protocol v9 a VESC fault code was a warning (`Vesc1Fault`, `Vesc2Fault`); current is limited by IT-36 (300 A). A faulted VESC stops its motor, so the underspeed limit aborts 100 ms later in MAINSTAGE, and in START the Pc check at T+1.0 s does | Medium | **Closed** (EL, 11 Dec): a fault code blocks FIRE and aborts from TERMINAL on, cold before T0, hot in START / MAINSTAGE: R-25 (protocol v10) | EL |
| D3 | ELEC-001 §9 row 14: motor temperature above 90 °C → HOT ABORT | No motor temperature channel: TT-38 / TT-39 are the VESC MOSFET temperatures. The firmware already reads the motor temperature from VESC status 4 (`tempMotorC`) but it is not a channel, and it is only real if a motor NTC is wired to the VESC | Medium | Motor NTC to the VESC; a channel per motor with a FIRE check (motor cool before a run) and a limit | EL, pump team |
| D4 | ELEC-001 §9 row 17: thrust above 3.0 kN → HOT ABORT | WT-34 is monitor only | Low: thrust follows Pc, which has an upper limit (26 bar(a)) | **Closed** (EL, 11 Dec): no WT-34 limit; the Pc upper limit covers it | S1 |
| D5 | ELEC-001 §9 row 18: a redline sensor faulty → hot: ABORT, cold: HOLD | Redundant groups vote (R-19): a failed unit is dropped and the burn goes on with the others; abort only when no healthy unit is left. Before FIRE a failed unit keeps FIRE blocked (R-05) | Low: a deliberate later design (Memo §5) | **Closed** (EL, 11 Dec): kept as designed | EL, S&O |
| D6 | ELEC-001 §9 row 16: tank overpressure → **vent** and abort | Before ignition the abort is cold and the vents open at once. Until this change, in a burn it ran SHUTDOWN: He valve V1 stays open and the vents closed until the pumps stop (0.4–3 s), PURGE keeps the vents closed 5 s more; the vents open in SAFING, 5.4–8 s after the limit tripped | High: a regulator failing open keeps filling a tank that is already above MEOP | **Closed** (EL, 11 Dec): V1 closes at once, the vents open once the mains are closed and stay open through PURGE, also when the limit trips in SHUTDOWN after a normal burn: R-26 | S3, EL |
| D7 | ELEC-001 §8 S10 and HOT ABORT step 4: N₂ purge of injector and chamber for 5 s | No purge valve in the output list; PURGE only waits (A3) | Medium | S3: is there a purge valve (He)? If yes it needs an output on the 24V_VALVE supply, not OUT15 (24V_AUX) | S3 |
| D8 | ELEC-001 §8 S6: igniter valves open at T−1.3 s; ignition confirmed by igniter pressure, plume light or igniter temperature | Spark unit E1 only; confirmation is the spark-unit current IT-35 ≥ 1 A (A2), which shows that the unit draws current, not that a flame is burning. An unlit chamber is caught by the Pc check at T+0.3 s, after 0.3 s of propellant flow | High | Deputy CE: igniter type and how a flame is confirmed (ion probe, photodiode, igniter pressure); add that channel to the confirmation | Deputy CE, EL |
| D9 | ELEC-001 §6, ELEC-002 §6.1: every raw sample to the SD card at full rate (PT-28 and VT at 32 kSPS) | The SD log holds 1 kHz values (VT as RMS); `LogWriter::rawAdc()` exists but the firmware does not call it | Medium: no safety effect, but combustion instability cannot be studied after a test | Log the fast ADC (AD7606) raw in START and MAINSTAGE; check the SD write rate on the bench | P2, EL |
