#pragma once

#include <obs.h>

#include <string>
#include <utility>
#include <vector>

namespace pc {

/* 一份 monitor_capture 子來源的識別。設定不同就必須是不同的擷取實例
 * （例如游標開關若共用，兩個來源會互相干擾）。 */
struct MonitorCaptureKey {
	std::string monitor_id;
	int method = 0; /* 0=自動, 1=DXGI, 2=WGC，與 monitor_capture 的 "method" 一致 */
	bool capture_cursor = true;
	bool force_sdr = false;

	friend bool operator==(const MonitorCaptureKey &a, const MonitorCaptureKey &b)
	{
		return a.monitor_id == b.monitor_id && a.method == b.method &&
		       a.capture_cursor == b.capture_cursor && a.force_sdr == b.force_sdr;
	}
	std::string describe() const;
};

/* 取得（必要時建立）一個共用的私有 monitor_capture 來源。
 *
 * 回傳的是「借用」指標：擁有權留在池子裡，呼叫端不可以 obs_source_release()，
 * 但必須用同一個指標呼叫 monitor_pool_release() 恰好一次。
 * 失敗回 nullptr。 */
obs_source_t *monitor_pool_acquire(const MonitorCaptureKey &key);

void monitor_pool_release(obs_source_t *source);

/* 模組卸載時釋放所有殘留的擷取來源。 */
void monitor_pool_shutdown();

/* 向 OBS 問出它自己認可的 monitor_id 清單（label, id）。
 * 用來驗證我們從 EnumDisplayDevices 算出的 id 是否被 monitor_capture 接受。
 * 實作方式是暫時建立一個 monitor_capture 來源並讀它的屬性清單。 */
std::vector<std::pair<std::string, std::string>> obs_monitor_id_list();

/* 把我們算出的 monitor_id 對應到 OBS 認可的值；
 * 若完全比對不到，回傳空字串。 */
std::string resolve_monitor_id(const std::string &candidate);

} // namespace pc
