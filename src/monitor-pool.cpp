#include "monitor-pool.hpp"
/* TODO: 由 OBS 來源 agent 實作 */
namespace pc {
std::string MonitorCaptureKey::describe() const { return monitor_id; }
obs_source_t *monitor_pool_acquire(const MonitorCaptureKey &) { return nullptr; }
void monitor_pool_release(obs_source_t *) {}
void monitor_pool_shutdown() {}
std::vector<std::pair<std::string, std::string>> obs_monitor_id_list() { return {}; }
std::string resolve_monitor_id(const std::string &c) { return c; }
} // namespace pc
