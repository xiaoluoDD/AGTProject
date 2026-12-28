-- AGT 滑槽记录表 | MySQL 只读查询 | 配合《日志与数据库排查手册》第 5 页
-- 仅使用获授权的只读连接。先单独执行 Q0，核对目标库，再选中所需的一条执行。
-- 按客户端时间替换示例起止值，含开始、不含结束。结果达到上限时缩短时段再查。
-- Q4、Q5、Q7、Q8、Q9 查当前状态。当前值可能与故障时不同。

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

-- Q4 当前生产指示。confirmed 为 1 表示已确认。历史见客户端“历史记录”。
SELECT seq_no, record_time, production_line, vehicle1, vehicle2, vehicle3, confirmed
FROM production_instruction_server
WHERE record_time IS NOT NULL AND record_time <> ''
ORDER BY record_time DESC, seq_no LIMIT 50;

-- Q5 当前异常和暂存的 PLC 报文。无结果也要对照当时的日志。
SELECT receive_time, report_status, is_current_exception, vehicle1, vehicle2, vehicle3
FROM production_instruction_plc_pending_reports
ORDER BY id DESC LIMIT 50;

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
SELECT id, model_code, model_name, `count` AS parts_per_tray
FROM model_bindings
WHERE model_code = '123'
ORDER BY id LIMIT 20;
