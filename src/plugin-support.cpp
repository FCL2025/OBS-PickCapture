#include "plugin-support.hpp"

#include <mutex>
#include <string>
#include <unordered_map>

namespace pc {

namespace {

/* std::unordered_map 是節點式容器，重新雜湊不會讓既有元素的位址失效，
 * 所以回傳 c_str() 是安全的。我們也從來不刪除項目。 */
std::mutex g_text_mutex;
std::unordered_map<std::string, std::string> g_text_cache;

} // namespace

const char *log_text(const char *key)
{
	if (!key)
		return "";

	std::lock_guard<std::mutex> lock(g_text_mutex);

	const auto found = g_text_cache.find(key);
	if (found != g_text_cache.end())
		return found->second.c_str();

	/* 語系已經被釋放時 obs_module_text() 會原樣回傳鍵名，不會是 nullptr。 */
	const char *translated = obs_module_text(key);
	const auto inserted = g_text_cache.emplace(key, translated ? translated : key);
	return inserted.first->second.c_str();
}

void preload_log_strings()
{
	/* OBS 的 free_module() 是先 free_locale() 再 unload()，所以卸載階段
	 * 還會用到的字串一定要在這裡先翻好，否則 log 裡只會出現鍵名。
	 * 其他訊息第一次用到時自然會被快取，不必列在這裡。 */
	static const char *const unload_time_keys[] = {
		"PickCapture.Log.Unloaded",
		"PickCapture.Log.PoolLeaked",
		"PickCapture.Log.PoolReleased",
	};

	for (const char *key : unload_time_keys)
		log_text(key);
}

} // namespace pc
