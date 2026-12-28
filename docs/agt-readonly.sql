-- AGT 滑槽记录表 | MySQL 只读查询 | 配合《数据库查询与界面对照》及《日志与数据库排查手册》
-- 仅使用获授权的只读连接。先单独执行 Q0，核对目标库，再选中所需的一条执行。
-- 按客户端时间替换示例起止值，含开始、不含结束。结果达到上限时缩短时段再查。
-- 工作区、暂存、基准和配置会更新。复盘过去的情况时，请同时核对历史表和日志。

-- Q0 目标库。空值或库名不符时先停止，向管理员确认连接。
SELECT DATABASE() AS selected_db;

-- Q1 搬运明细。需要限定滑槽时，在 ORDER BY 前另起一行加 AND slot_no = 2103
SELECT id, `time`, slot_no, status, model_code, model_name, `count`
FROM data_records
WHERE `time` >= '2026-11-03 00:00:00'
  AND `time` <  '2026-11-03 00:10:00'
ORDER BY `time` DESC, id DESC LIMIT 100;

-- Q2 按车型与动作计托。与车型汇总核对时要选同一状态和时段。件数另算。
SELECT status, model_name, COUNT(*) AS trays
FROM data_records
WHERE `time` >= '2026-11-03 00:00:00'
  AND `time` <  '2026-11-03 00:10:00'
  AND status IN ('实托盘搬出', '空托盘搬入')
  AND TRIM(model_name) <> ''
GROUP BY status, model_name
ORDER BY status, model_name LIMIT 100;

-- Q3 报错。当前与历史分开标识，同序号可能被复用，请按时间和内容对照。
SELECT '当前' AS origin, error_time, seq_no, error_message
FROM production_instruction_errors
WHERE error_time >= '2026-11-03 00:00:00' AND error_time < '2026-11-03 00:10:00'
UNION ALL
SELECT '历史', error_time, seq_no, error_message
FROM production_instruction_errors_history
WHERE error_time >= '2026-11-03 00:00:00' AND error_time < '2026-11-03 00:10:00'
ORDER BY error_time DESC, seq_no LIMIT 100;

-- Q4 当前生产指示。screen_no 对应下方工作区序号。历史见 Q13。
SELECT seq_no, seq_no - 7 AS screen_no, record_time, production_line,
       vehicle1, vehicle2, vehicle3, confirmed
FROM production_instruction_server
WHERE seq_no >= 8
  AND (vehicle1 <> '' OR vehicle2 <> '' OR vehicle3 <> '')
ORDER BY seq_no LIMIT 100;

-- Q5 当前异常和暂存的 PLC 报文。receive_time 是保存队列时写入的时间。收包时间查日志。
SELECT receive_time, report_status, is_current_exception, vehicle1, vehicle2, vehicle3
FROM production_instruction_plc_pending_reports
ORDER BY is_current_exception DESC, id ASC LIMIT 50;

-- Q6 历史车型对比。1 待对比，2 成功，3 失败，4 人工确认通过。记录时间为空时采用归档时间。
SELECT COALESCE(NULLIF(record_time, ''), archive_time) AS event_time,
       archive_time, seq_no, mapped_seq, production_line, compare_status,
       vehicle1, vehicle2, vehicle3, input_source
FROM production_instruction_plc_history
WHERE COALESCE(NULLIF(record_time, ''), archive_time) >= '2026-11-03 00:00:00'
  AND COALESCE(NULLIF(record_time, ''), archive_time) <  '2026-11-03 00:10:00'
ORDER BY event_time DESC, id DESC LIMIT 100;

-- Q7 当前计划基准。按车型和产线一起核对。不能凭当前值还原过去每次托数变化。
SELECT production_line, vehicle_code, vehicle_part_name, plan_qty, update_time
FROM assembly_plan_counters
ORDER BY update_time DESC, plan_key LIMIT 50;

-- Q8 人工修正。请替换为班次开始日期与班次名称，跨零点的夜班沿用开始日。
SELECT shift_key, model_name, status, count_value, update_time
FROM project_group_manual_counts
WHERE shift_key = '2026-11-02_夜班'
ORDER BY update_time DESC, model_name LIMIT 100;

-- Q9 车型绑定。将示例 123 换成日志 DEC 后的十进制车型代码。
SELECT id, assembly_number, model_code, model_name, `count` AS parts_per_tray, current_pallet_count
FROM model_bindings
WHERE model_code = '123'
ORDER BY id LIMIT 20;

-- Q10 车型对比工作区。工作区第 1 行对应 seq_no = 8。mapped_seq 是生产指示界面序号。
SELECT seq_no, seq_no - 7 AS screen_no, mapped_seq, production_line,
       vehicle1, vehicle2, vehicle3, compare_status, pending_compare, input_source, record_time
FROM production_instruction_plc
WHERE seq_no >= 8
  AND (vehicle1 <> '' OR vehicle2 <> '' OR vehicle3 <> '')
ORDER BY seq_no LIMIT 100;

-- Q11 生产指示对比页上方两区。保留空白行方便对照画面。实际搬运时间查 Q1。
SELECT '实托盘搬出' AS area_name, seq_no, vehicle1, vehicle2, vehicle3
FROM production_instruction_server WHERE seq_no BETWEEN 1 AND 7
UNION ALL
SELECT '空托盘返回', seq_no, vehicle1, vehicle2, vehicle3
FROM production_instruction_plc WHERE seq_no BETWEEN 1 AND 7
ORDER BY area_name, seq_no LIMIT 14;

-- Q12 实时记录。程序按当前班次清理，只查仍保留的批次。一行可有多个车型。
SELECT record_time, vehicle_names, shift_type
FROM production_instruction_realtime
ORDER BY id DESC LIMIT 100;

-- Q13 生产指示历史。按记录时间查，与界面按日期查看的字段一致。
SELECT id, record_time, archive_time, seq_no, production_line, vehicle1, vehicle2, vehicle3, confirmed
FROM production_instruction_server_history
WHERE record_time >= '2026-11-03 00:00:00' AND record_time < '2026-11-03 00:10:00'
ORDER BY record_time DESC, id DESC LIMIT 100;

-- Q14 当前便次。按对照表中的 stat_type 区分计划与实际，不要把汇总行重复相加。
SELECT stat_type, count_value, update_time
FROM statistics_info ORDER BY stat_type LIMIT 50;

-- Q15 换班保存的实际便次。按保存时间查最近的记录，同时核对 shift_date。
SELECT shift_type, shift_date, shift_time, actual_count, create_time
FROM shift_records ORDER BY create_time DESC, id DESC LIMIT 20;

-- Q16 班次起止。若结束早于开始，结束时刻在次日。
SELECT shift_type, start_time, end_time, update_time
FROM shift_config ORDER BY shift_type LIMIT 10;

-- Q17 实际便次的分段时间。slot_index 按 0 至 5 排列。
SELECT shift_type, slot_index, start_time, end_time
FROM actual_statistics_time_config ORDER BY shift_type, slot_index LIMIT 12;

-- Q18 区域自定义名称。仅选出四个名称配置，现场名称以界面为准。
SELECT config_type, ip_address AS area_title
FROM connection_configs
WHERE config_type IN ('area_name_0', 'area_name_1', 'area_name_2', 'area_name_3')
ORDER BY config_type LIMIT 4;
