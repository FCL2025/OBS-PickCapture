#include "monitor-pool.hpp"

#include <obs-module.h>

#include <cctype>
#include <cstdio>
#include <memory>
#include <mutex>

#include "plugin-support.hpp"

namespace pc {

namespace {

struct PoolEntry {
	MonitorCaptureKey key;
	obs_source_t *source = nullptr;
	int refcount = 0;
};

/* 池子本身很小（通常 1~2 個項目），用 vector 線性搜尋就夠，
 * 也省掉替 MonitorCaptureKey 寫 hash 的麻煩。 */
std::mutex g_pool_mutex;
std::vector<PoolEntry> g_pool;
int g_name_counter = 0;

bool equals_ignore_case(const std::string &a, const std::string &b)
{
	if (a.size() != b.size())
		return false;

	for (size_t i = 0; i < a.size(); ++i) {
		const int ca = std::tolower(static_cast<unsigned char>(a[i]));
		const int cb = std::tolower(static_cast<unsigned char>(b[i]));
		if (ca != cb)
			return false;
	}
	return true;
}

obs_data_t *build_settings(const MonitorCaptureKey &key)
{
	/* 這些鍵名對照 OBS 的 win-capture/monitor-capture.c，
	 * 已用使用者現有的場景檔（monitor_id 是裝置介面路徑）驗證過。 */
	obs_data_t *settings = obs_data_create();
	obs_data_set_string(settings, "monitor_id", key.monitor_id.c_str());
	obs_data_set_int(settings, "method", key.method);
	obs_data_set_bool(settings, "capture_cursor", key.capture_cursor);
	obs_data_set_bool(settings, "force_sdr", key.force_sdr);
	return settings;
}

} // namespace

std::string MonitorCaptureKey::describe() const
{
	char buf[64];
	snprintf(buf, sizeof(buf), " (method=%d cursor=%d sdr=%d)", method, capture_cursor ? 1 : 0,
		 force_sdr ? 1 : 0);
	return monitor_id + buf;
}

obs_source_t *monitor_pool_acquire(const MonitorCaptureKey &key)
{
	if (key.monitor_id.empty())
		return nullptr;

	std::lock_guard<std::mutex> lock(g_pool_mutex);

	for (PoolEntry &entry : g_pool) {
		if (entry.key == key) {
			entry.refcount++;
			return entry.source;
		}
	}

	obs_data_t *settings = build_settings(key);

	char name[128];
	snprintf(name, sizeof(name), "pickcapture-display-%d", ++g_name_counter);

	obs_source_t *source = obs_source_create_private("monitor_capture", name, settings);
	obs_data_release(settings);

	if (!source) {
		PC_ERROR(LT_("PickCapture.Log.PoolCreateFailed"), key.describe().c_str());
		return nullptr;
	}

	PC_INFO(LT_("PickCapture.Log.PoolCreated"), name, key.describe().c_str());

	PoolEntry entry;
	entry.key = key;
	entry.source = source;
	entry.refcount = 1;
	g_pool.push_back(entry);

	return source;
}

void monitor_pool_release(obs_source_t *source)
{
	if (!source)
		return;

	obs_source_t *to_release = nullptr;

	{
		std::lock_guard<std::mutex> lock(g_pool_mutex);

		for (size_t i = 0; i < g_pool.size(); ++i) {
			if (g_pool[i].source != source)
				continue;

			if (--g_pool[i].refcount > 0)
				return;

			PC_INFO(LT_("PickCapture.Log.PoolReleased"), g_pool[i].key.describe().c_str());
			to_release = g_pool[i].source;
			g_pool.erase(g_pool.begin() + static_cast<ptrdiff_t>(i));
			break;
		}
	}

	/* 在鎖外面釋放：obs_source_release 可能觸發 OBS 內部回呼。 */
	if (to_release)
		obs_source_release(to_release);
}

void monitor_pool_shutdown()
{
	std::vector<obs_source_t *> leftovers;

	{
		std::lock_guard<std::mutex> lock(g_pool_mutex);
		for (const PoolEntry &entry : g_pool) {
			if (entry.refcount > 0)
				PC_WARN(LT_("PickCapture.Log.PoolLeaked"), entry.refcount,
					entry.key.describe().c_str());
			leftovers.push_back(entry.source);
		}
		g_pool.clear();
	}

	for (obs_source_t *source : leftovers)
		obs_source_release(source);
}

std::vector<std::pair<std::string, std::string>> obs_monitor_id_list()
{
	std::vector<std::pair<std::string, std::string>> list;

	/* 保險機制：不猜 OBS 想要什麼格式的 monitor_id，直接問它自己的屬性清單。
	 * 暫時建立一個 monitor_capture、讀完屬性就丟掉。 */
	obs_source_t *probe = obs_source_create_private("monitor_capture", "pickcapture-monitor-probe", nullptr);
	if (!probe) {
		PC_WARN("%s", LT_("PickCapture.Log.ProbeFailed"));
		return list;
	}

	obs_properties_t *props = obs_source_properties(probe);
	if (props) {
		obs_property_t *prop = obs_properties_get(props, "monitor_id");
		if (prop) {
			const size_t count = obs_property_list_item_count(prop);
			for (size_t i = 0; i < count; ++i) {
				const char *name = obs_property_list_item_name(prop, i);
				const char *value = obs_property_list_item_string(prop, i);
				if (value && *value)
					list.emplace_back(name ? name : "", value);
			}
		}
		obs_properties_destroy(props);
	}

	obs_source_release(probe);
	return list;
}

std::string resolve_monitor_id(const std::string &candidate)
{
	if (candidate.empty())
		return {};

	const auto list = obs_monitor_id_list();
	if (list.empty()) {
		/* OBS 沒給清單（例如探針建立失敗），只能相信我們自己算出來的值。 */
		return candidate;
	}

	for (const auto &item : list) {
		if (equals_ignore_case(item.second, candidate))
			return item.second; /* 回傳 OBS 自己的寫法，大小寫以它為準 */
	}

	return {};
}

} // namespace pc
