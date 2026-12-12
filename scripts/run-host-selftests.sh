#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="$(mktemp -d "${repo_root}/.selftests.XXXXXX")"
trap 'rm -rf "${build_dir}"' EXIT

cc_bin="${CC:-cc}"
cflags=(-std=c11 -Wall -Wextra -Werror)

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_gps/include" \
    "${repo_root}/tests/gps_stream_selftest.c" \
    "${repo_root}/components/esp_bms_gps/esp_bms_gps_stream.c" \
    -o "${build_dir}/gps_stream_selftest"
"${build_dir}/gps_stream_selftest"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_idf_runtime/include" \
    -I"${repo_root}/components/esp_bms_gps/include" \
    "${repo_root}/tests/speed_dashboard_selftest.c" \
    "${repo_root}/components/esp_bms_idf_runtime/esp_bms_speed_dashboard.c" \
    "${repo_root}/components/esp_bms_gps/esp_bms_gps_stream.c" \
    -o "${build_dir}/speed_dashboard_selftest"
"${build_dir}/speed_dashboard_selftest"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_idf_runtime/include" \
    "${repo_root}/tests/ride_records_selftest.c" \
    "${repo_root}/components/esp_bms_idf_runtime/esp_bms_ride_records.c" \
    -o "${build_dir}/ride_records_selftest"
"${build_dir}/ride_records_selftest"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_fardriver_protocol/include" \
    "${repo_root}/tests/fardriver_protocol_selftest.c" \
    "${repo_root}/components/esp_fardriver_protocol/esp_fardriver_protocol.c" \
    -lm \
    -o "${build_dir}/fardriver_protocol_selftest"
"${build_dir}/fardriver_protocol_selftest"
printf '%s\n' "FarDriver protocol self-test passed"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_bms_ble/protocols" \
    -I"${repo_root}/components/esp_bms_bms_ble/protocols/yanyang" \
    "${repo_root}/tests/yanyang_bms_protocol_selftest.c" \
    "${repo_root}/components/esp_bms_bms_ble/protocols/yanyang/esp_bms_yanyang_protocol.c" \
    -o "${build_dir}/yanyang_bms_protocol_selftest"
"${build_dir}/yanyang_bms_protocol_selftest"
printf '%s\n' "Yanyang BMS protocol self-test passed"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_bms_ble/protocols" \
    -I"${repo_root}/components/esp_bms_bms_ble/protocols/ant" \
    "${repo_root}/tests/ant_bms_protocol_selftest.c" \
    "${repo_root}/components/esp_bms_bms_ble/protocols/ant/esp_bms_ant_protocol.c" \
    -o "${build_dir}/ant_bms_protocol_selftest"
"${build_dir}/ant_bms_protocol_selftest"
printf '%s\n' "ANT BMS protocol self-test passed"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_idf_runtime/include" \
    "${repo_root}/tests/capacity_estimate_selftest.c" \
    "${repo_root}/components/esp_bms_idf_runtime/esp_bms_capacity_estimate.c" \
    -o "${build_dir}/capacity_estimate_selftest"
"${build_dir}/capacity_estimate_selftest"
printf '%s\n' "Capacity estimate self-test passed"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_idf_runtime/include" \
    "${repo_root}/tests/cast_protocol_selftest.c" \
    "${repo_root}/components/esp_bms_idf_runtime/esp_bms_cast_protocol.c" \
    -o "${build_dir}/cast_protocol_selftest"
"${build_dir}/cast_protocol_selftest"
printf '%s\n' "Cast protocol self-test passed"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_idf_runtime/include" \
    "${repo_root}/tests/ble_media_hid_protocol_selftest.c" \
    -o "${build_dir}/ble_media_hid_protocol_selftest"
"${build_dir}/ble_media_hid_protocol_selftest"
printf '%s\n' "BLE media HID protocol self-test passed"

for brand in jk jbd daly bluebabe mingtang tianpower; do
    "${cc_bin}" "${cflags[@]}" \
        -I"${repo_root}/components/esp_bms_bms_ble/protocols" \
        -I"${repo_root}/components/esp_bms_bms_ble/protocols/${brand}" \
        "${repo_root}/tests/${brand}_bms_protocol_selftest.c" \
        "${repo_root}/components/esp_bms_bms_ble/protocols/${brand}/esp_bms_${brand}_protocol.c" \
        -o "${build_dir}/${brand}_bms_protocol_selftest"
    "${build_dir}/${brand}_bms_protocol_selftest"
done
printf '%s\n' "JK/JBD/Daly/Bluebabe/Mingtang/TianPower BMS protocol self-tests passed"

"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_bms_ble/protocols" \
    -I"${repo_root}/components/esp_bms_bms_ble/protocols/em02" \
    "${repo_root}/tests/em02_bms_protocol_selftest.c" \
    "${repo_root}/components/esp_bms_bms_ble/protocols/em02/esp_bms_em02_protocol.c" \
    -o "${build_dir}/em02_bms_protocol_selftest"
"${build_dir}/em02_bms_protocol_selftest"
printf '%s\n' "EM02 BMS protocol self-test passed"

for brand in bluestone fardriver lingbo yuanqu_foc datai suniu yanxin zhike jh ausi jiazhou xinda hobbywing dunen apt_a8 apt_legacy; do
    if [[ ! -f "${repo_root}/tests/${brand}_ctrl_protocol_selftest.c" ]]; then
        continue
    fi
    "${cc_bin}" "${cflags[@]}" \
        -I"${repo_root}/components/esp_bms_controller_protocol/include" \
        -I"${repo_root}/components/esp_fardriver_protocol/include" \
        -I"${repo_root}/components/esp_bms_controller_protocol/protocols/${brand}" \
        "${repo_root}/tests/${brand}_ctrl_protocol_selftest.c" \
        "${repo_root}/components/esp_bms_controller_protocol/protocols/${brand}/esp_bms_ctrl_${brand}.c" \
        -o "${build_dir}/${brand}_ctrl_protocol_selftest"
    "${build_dir}/${brand}_ctrl_protocol_selftest"
done
"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_controller_protocol/include" \
    -I"${repo_root}/components/esp_bms_controller_protocol/protocols/apt_auto" \
    -I"${repo_root}/components/esp_bms_controller_protocol/protocols/apt_a8" \
    -I"${repo_root}/components/esp_bms_controller_protocol/protocols/apt_legacy" \
    "${repo_root}/tests/apt_auto_ctrl_protocol_selftest.c" \
    "${repo_root}/components/esp_bms_controller_protocol/protocols/apt_auto/esp_bms_ctrl_apt_auto.c" \
    "${repo_root}/components/esp_bms_controller_protocol/protocols/apt_a8/esp_bms_ctrl_apt_a8.c" \
    "${repo_root}/components/esp_bms_controller_protocol/protocols/apt_legacy/esp_bms_ctrl_apt_legacy.c" \
    -o "${build_dir}/apt_auto_ctrl_protocol_selftest"
"${build_dir}/apt_auto_ctrl_protocol_selftest"
"${cc_bin}" "${cflags[@]}" \
    -I"${repo_root}/components/esp_bms_controller_protocol/include" \
    -I"${repo_root}/components/esp_bms_controller_protocol/protocols/apt_ausi" \
    -I"${repo_root}/components/esp_bms_controller_protocol/protocols/apt_legacy" \
    "${repo_root}/tests/apt_ausi_ctrl_protocol_selftest.c" \
    "${repo_root}/components/esp_bms_controller_protocol/protocols/apt_ausi/esp_bms_ctrl_apt_ausi.c" \
    "${repo_root}/components/esp_bms_controller_protocol/protocols/apt_legacy/esp_bms_ctrl_apt_legacy.c" \
    -o "${build_dir}/apt_ausi_ctrl_protocol_selftest"
"${build_dir}/apt_ausi_ctrl_protocol_selftest"
printf '%s\n' "Controller protocol self-tests passed"

python3 "${repo_root}/scripts/push-agnss.py" --self-test
python3 "${repo_root}/scripts/build-firmware.py" --self-test

python3 -m unittest discover -s "${repo_root}/tests" -p 'test_bms_*.py'
