# @probebench/poller

`previewDiagnosticsCleanup(id)`/`clearReviewedDiagnostics(id,token)`只操作已有driver的本地诊断内存，不创建/连接/采样。条件绑定公开完整目标、原driver引用、连接签名及ConfigStore生命周期Symbol；10分钟、最多100条本实例条件，过期惰性清理。拒绝/未知条件不重放，完成条件返原结果；只支持明确同步清空/读回归零的内建诊断契约。原clearDeviceDiagnostics保留无条件兼容，RTU共享影响与测试边界见[说明](../../docs/develop/60-通信诊断清空确认与结果隔离.md)。

Modbus 轮询引擎。注入 `config` + `modbus` + `store`，提供 `ctx.poller`。

## 依赖

```ts
export const inject = ['config', 'modbus', 'store']
```

## 配置（schemastery）

| 字段 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `pollIntervalMs` | number | 1000 | 全局回退轮询间隔（无设备或设备未设 `poll_interval_ms` 时用） |
| `connectRetryMs` | number | 5000 | 连接失败后的冷却期（毫秒），期内不重建连接 |
| `watchdogTimeoutMs` | number | 30000 | 无采集结果或错误时的检测下限，按分组间隔、最长读取、重试和重连预算延长 |
| `autoResetFailThreshold` | number | 3 | 通道连续读取失败后重建驱动，设为 0 可关闭 |
| `autoResetCooldownMs` | number | 5000 | 两次自动重建驱动之间的最短等待时间 |

## 服务 `ctx.poller`

```ts
interface RegisterGroup { id; functionCode; startAddress; quantity; slaveId? }
interface Device { id; host; port; groups: RegisterGroup[] }

interface Poller {
  pollOnce(device: Device): Promise<void>  // 一次性轮询（测试/手动）
  startAll(): void                          // 对 config 中所有 active 主站设备循环轮询
  stopAll(): void                           // 停止所有循环 + 断开连接
  getScheduleStats(objectId: number): DevicePollStats
  write(objectId, address, values: number[], method?, slaveId?): Promise<void>  // FC06 单写 / FC16 多写（values 为已按类型编码的 16 位字数组，32/64 位多个字）
}
```

## 行为

- `pollOnce` 单次连接 TCP，读取指定分组，写入并刷新存储后断开。
- `startAll` 读取启用的主站和分组，按最早到期时间唤醒。TCP 按设备复用连接，RTU 按串口串行调度。
- 每次轮询结果：`ctx.emit('poller/result', { objectId, points })` + `ctx.store.write(points)`。
- 每个协议响应内的字共享时间戳与独立 UUID `batchId`。FC03/FC04 超过 125 字时，拆读边界避开已配置的有效多字点位，避免把不同响应的字拼成一个数值。batchId 已保留到事件、热缓存和冷库，但本身不能证明从站来源。
- `pollOnce` 与轮询事件按字携带目标 `slaveId`。读取缓存和历史时同时核对设备、从站、数据区及地址。
- **按组捕获故障** 连接失败或本次读取失败时记录当前分组，错误消息已归一化
  （`Timeout` / `Illegal Data Address` / `connect ECONNREFUSED ...`）。
- 故障/恢复事件：`poller/group-error`（`{ objectId, groupId, error }`，值变化才发）与
  `poller/group-ok`（`{ groupId }`，读成功且之前有错才发）——供 api 转发 WS、前端显示红色徽标。
- **连接失败冷却**：坏串口/坏地址在 `connectRetryMs` 内不每轮重建连接，避免对坏端口反复 open
  （也会造成 RTU 串行队列堆积）。
- **看门狗兜底**：启用且有分组、但长时间既无结果也无错误上报的设备，主动发
  `poller/group-error`（`No response (watchdog)`），避免像「RTU open 静默卡死」那样永久无反馈。
- **RTU 串口引用计数释放**：`releaseUnusedRtuDrivers()` 每轮检查，当「最后一台启用、非 slave 的
  RTU 设备」被停用或删除时，`disconnect()` 释放共享串口（不再只能重启进程释放 COM）。

## 主站调度和实测

在「后台设置 → 通信时序与轮询」调整计划。设备默认间隔 1000 ms，单次请求超时 3000 ms。缺少调度模式的旧设备和旧 JSON 备份按逐组步进处理。

- 新设备默认整轮扫描（`cycle`）。每组完成后按 `intervalMs` 计算下一次到期时间，留空继承设备的 `pollIntervalMs`。先读最早到期的组，同时到期时按优先级（1 高、2 普通、3 低）、列表顺序、ID 排序。更改周期按上次完成时间重算，在途读取结束后使用新周期。
- 逐组步进（`step`）按优先级和列表顺序轮转，每组或每批完成后等待设备间隔与帧间距的较大值。切回整轮扫描时恢复使用已保存的分组独立周期。
- FC01/02 每帧最多 2000 位，FC03/04 每帧最多 125 字。RTU 自动帧间距为 20 ms 且至少满足本程序的 T3.5 保护值，TCP 自动间距为 0 ms。临时读错误默认重试 0 次，可设为 0–5 次，默认重试间隔 50 ms。设备明确的协议异常直接报告。写入得到确认后默认优先回读目标组。
- 「平均周期」按相邻分组轮询开始时间计算，两次轮询后可见。「轮询成功率」按最终成功的分组读取数除以轮询次数计算，重试单独计数。「平均响应」只统计成功读取的数据帧。
- 「本设备读取负载」为设备等待各次读取返回的累计时间占统计时长的比例，包含失败尝试，排除排队、重试前等待和帧间等待。统计从启用或修改采集计划开始。「连续整轮理论下限」按启用组、帧数、帧间距和 RTU 串口传输耗时估算。实际周期还受设备处理、网络、共享通道和重试影响。

## 旧采集结果隔离

采集前用ConfigStore的进程内来源条件绑定设备快照；RTU排队后、连接返回、每批读取前后及发布前复核。来源变化、配置重开/删除、停止或驱动被替换后，旧结果不再发布/写入存储，旧错误不改变新通道的故障与冷却状态。停止清空到期队列，旧生命周期的finalizer不能写回新到期时间。不是取消已发出的Modbus请求，底层挂起仍依赖原有超时/断开逻辑。

驱动缓存按实际TCP IP/端口或RTU路径与串口参数绑定，不只按设备ID/串口键复用。连接完成需仍拥有本次槽位，失效的待连接驱动断开后丢弃。pollOnce仍可使用没有配置记录的临时ID，但全过程须保持当前配置scope且该ID仍未被创建；已配置ID仅接受匹配其主站TCP目标的参数，变化明确拒绝，不改读新目标。

poller/result新增仅进程内的readOrigin发布条件；录制会核对，复制/JSON往返不能重建。WS仍只发原objectId/points，历史字段不变；batchId仍是协议响应批次，不是此句柄。未部署/实机验证，跨进程绕过ConfigStore的ABA、相同参数下物理换机和无句柄的旧自定义事件不在保证内，见[设计与离线回归](../../docs/develop/44-旧采集器迟到结果隔离.md)。

循环采集依赖 store 的定期刷新（`flushIntervalMs`）。
