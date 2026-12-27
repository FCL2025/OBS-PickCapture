#include "ui/window-toolbar.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QComboBox>
#include <QEvent>
#include <QLabel>
#include <QMainWindow>
#include <QPointer>
#include <QStandardItemModel>
#include <QTimer>
#include <QWheelEvent>

#include <string>

#include "pick-capture-source.hpp"
#include "plugin-support.hpp"

/* OBS 的來源工具列沒有給第三方來源用的擴充點：
 * OBSBasic::UpdateContextBar() 是用寫死的來源 id 決定要放哪個元件，不認得的 id
 * 就留白。所以這裡自己把元件放進那塊空白（objectName 為 emptySpace 的 QFrame）。
 *
 * 放進去之後就完全照 OBS 的規矩走：選到別的來源時，OBS 的 ClearContextBar()
 * 會把 layout 裡的第一個元件刪掉，我們的元件也就跟著被清除。
 *
 * 這些 objectName 不是公開 API。未來 OBS 改版找不到時只會記一行 log、
 * 不顯示下拉選單，其他功能不受影響。
 *
 * 這個檔案刻意不使用 Q_OBJECT（只連接 Qt 內建的訊號），所以建置不需要 moc。 */

namespace pc {

namespace {

/* 對照 OBSBasic::UpdateContextBarVisibility()：主視窗比這還窄時 OBS 會收起元件 */
constexpr int kMinimumBarWidth = 600;

/* ------------------------------------------------------------------------- */
/* 復原／重做                                                                  */
/* ------------------------------------------------------------------------- */

std::string snapshot_settings(obs_source_t *source)
{
	obs_data_t *settings = obs_source_get_settings(source);
	obs_data_t *wrapper = obs_data_create();
	obs_data_set_string(wrapper, "uuid", obs_source_get_uuid(source));
	obs_data_set_obj(wrapper, "settings", settings);

	std::string json = obs_data_get_json(wrapper);

	obs_data_release(wrapper);
	obs_data_release(settings);
	return json;
}

void restore_settings(const char *json)
{
	obs_data_t *wrapper = obs_data_create_from_json(json);
	if (!wrapper)
		return;

	obs_source_t *source = obs_get_source_by_uuid(obs_data_get_string(wrapper, "uuid"));
	obs_data_t *settings = obs_data_get_obj(wrapper, "settings");

	if (source && settings)
		obs_source_reset_settings(source, settings);

	obs_data_release(settings);
	obs_source_release(source);
	obs_data_release(wrapper);
}

/* ------------------------------------------------------------------------- */
/* 下拉選單                                                                    */
/* ------------------------------------------------------------------------- */

class WindowCombo : public QComboBox {
public:
	explicit WindowCombo(QWidget *parent, obs_weak_source_t *weak) : QComboBox(parent), weak_(weak) {}

	void populate()
	{
		obs_source_t *source = obs_weak_source_get_source(weak_);
		if (!source)
			return;

		const QSignalBlocker blocker(this);
		clear();

		int current = -1;
		for (const WindowChoice &choice : window_choices(source)) {
			addItem(QString::fromStdString(choice.name), QString::fromStdString(choice.value));

			if (choice.current)
				current = count() - 1;

			/* 已經選好但目前不在桌面上的視窗：看得到、不能點，跟 OBS 一致 */
			if (!choice.available) {
				if (auto *items = qobject_cast<QStandardItemModel *>(model()))
					items->item(count() - 1)->setEnabled(false);
			}
		}

		/* 區域模式下沒有目前視窗，-1 會顯示提示文字 */
		setCurrentIndex(current);
		obs_source_release(source);
	}

	/* 每次展開都重抓一次，不必像內建的那樣得重新點選來源才會更新 */
	void showPopup() override
	{
		populate();
		QComboBox::showPopup();
	}

protected:
	/* 滑鼠剛好停在上面滾滾輪，不該把直播中的擷取目標換掉 */
	void wheelEvent(QWheelEvent *event) override { event->ignore(); }

private:
	obs_weak_source_t *weak_; /* 由 WindowToolbar 持有 */
};

class WindowToolbar : public QWidget {
public:
	WindowToolbar(QWidget *parent, obs_source_t *source)
		: QWidget(parent),
		  weak_(obs_source_get_weak_source(source))
	{
		/* 版面參數對照 OBS 的 device-select-toolbar.ui，看起來才會跟內建的一樣 */
		auto *layout = new QHBoxLayout(this);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSizeConstraint(QLayout::SetNoConstraint);

		auto *label = new QLabel(QString::fromUtf8(T_("PickCapture.Window")), this);
		label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
		label->setMinimumHeight(22);

		combo_ = new WindowCombo(this, weak_);
		combo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		combo_->setMinimumHeight(22);
		combo_->setMaximumWidth(600);
		combo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		combo_->setPlaceholderText(QString::fromUtf8(T_("PickCapture.Toolbar.Placeholder")));
		label->setBuddy(combo_);

		layout->addWidget(label);
		layout->addWidget(combo_, 1);
		layout->addStretch();

		combo_->populate();

		/* activated 只在使用者親手選擇時觸發，程式更新清單不會誤觸 */
		connect(combo_, &QComboBox::activated, this, [this](int index) { choose(index); });

		signal_handler_connect(obs_source_get_signal_handler(source), "update", on_source_update, this);
	}

	~WindowToolbar() override
	{
		/* libobs 發送訊號時會鎖住同一把 mutex，所以 disconnect 返回之後
		 * 保證不會再有回呼碰到 this。 */
		if (obs_source_t *source = obs_weak_source_get_source(weak_)) {
			signal_handler_disconnect(obs_source_get_signal_handler(source), "update", on_source_update,
						  this);
			obs_source_release(source);
		}

		/* combo_ 還會用到 weak_，先刪它 */
		delete combo_;
		obs_weak_source_release(weak_);
	}

	bool is_for(obs_source_t *source) const { return obs_weak_source_references_source(weak_, source); }

private:
	/* 設定從別處改了（用滑鼠選取、屬性視窗、復原）。可能來自任何執行緒。 */
	static void on_source_update(void *param, calldata_t *)
	{
		auto *self = static_cast<WindowToolbar *>(param);
		QMetaObject::invokeMethod(
			self,
			[self]() {
				/* 清單正展開著就別動它，下次展開本來就會重抓 */
				if (!self->combo_->view()->isVisible())
					self->combo_->populate();
			},
			Qt::QueuedConnection);
	}

	void choose(int index)
	{
		if (index < 0)
			return;

		const std::string window = combo_->itemData(index).toString().toStdString();

		obs_source_t *source = obs_weak_source_get_source(weak_);
		if (!source)
			return;

		const std::string before = snapshot_settings(source);
		if (select_window(source, window)) {
			const std::string after = snapshot_settings(source);
			const QString name = QString::fromUtf8(obs_frontend_get_locale_string("Undo.Properties"))
						     .arg(QString::fromUtf8(obs_source_get_name(source)));
			obs_frontend_add_undo_redo_action(name.toUtf8().constData(), restore_settings,
							  restore_settings, before.c_str(), after.c_str(), false);
		}

		obs_source_release(source);
	}

	obs_weak_source_t *weak_;
	WindowCombo *combo_ = nullptr;
};

/* ------------------------------------------------------------------------- */
/* 掛載                                                                        */
/* ------------------------------------------------------------------------- */

/* 盯著來源工具列，在 OBS 留白的時候補上我們的元件。
 *
 * UpdateContextBar() 沒有對外通知，但它每次都會更新來源名稱與圖示，
 * 這必然會讓那幾個容器收到版面事件，藉此得知該重新檢查了。 */
class ToolbarHost : public QObject {
public:
	static ToolbarHost *create(QMainWindow *main)
	{
		auto *central = main->findChild<QWidget *>("centralwidget");
		auto *bar = main->findChild<QWidget *>("contextContainer");
		auto *space = main->findChild<QWidget *>("emptySpace");
		auto *icon = main->findChild<QWidget *>("contextSourceIcon");
		auto *label = main->findChild<QLabel *>("contextSourceLabel");

		if (!central || !bar || !space || !space->layout() || !icon || !label)
			return nullptr;

		return new ToolbarHost(main, central, bar, space, icon, label);
	}

	~ToolbarHost() override { delete toolbar_; }

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		switch (event->type()) {
		case QEvent::LayoutRequest:
		case QEvent::ChildAdded:
		case QEvent::ChildRemoved:
		case QEvent::Resize:
		case QEvent::Show:
			schedule();
			break;
		default:
			break;
		}

		return QObject::eventFilter(watched, event);
	}

private:
	ToolbarHost(QMainWindow *main, QWidget *central, QWidget *bar, QWidget *space, QWidget *icon, QLabel *label)
		: QObject(main),
		  central_(central),
		  bar_(bar),
		  space_(space),
		  icon_(icon),
		  label_(label)
	{
		bar_->installEventFilter(this);
		space_->installEventFilter(this);
		label_->parentWidget()->installEventFilter(this);
		schedule();
	}

	/* 等 UpdateContextBar() 整個跑完再檢查，順便把同一輪的多個事件併成一次 */
	void schedule()
	{
		if (scheduled_)
			return;

		scheduled_ = true;
		QTimer::singleShot(0, this, [this]() {
			scheduled_ = false;
			refresh();
		});
	}

	/* 工具列目前顯示的精準擷取來源（已加參考），不是的話回傳 nullptr。
	 * 直接看 OBS 顯示的名稱，多選或群組時才會跟 OBS 認定的是同一個。 */
	obs_source_t *displayed_source() const
	{
		/* 沒有選取來源時 OBS 會藏起圖示，標籤則是「未選擇來源」 */
		if (bar_->isHidden() || icon_->isHidden() || central_->width() < kMinimumBarWidth)
			return nullptr;

		obs_source_t *source = obs_get_source_by_name(label_->text().toUtf8().constData());
		if (source && !is_pick_capture_source(source)) {
			obs_source_release(source);
			source = nullptr;
		}
		return source;
	}

	void refresh()
	{
		obs_source_t *source = displayed_source();

		if (toolbar_ && (!source || !toolbar_->is_for(source)))
			delete toolbar_;

		/* 空位被別人（OBS 或其他外掛）用掉時不要搶 */
		if (source && !toolbar_ && space_->layout()->count() == 0) {
			toolbar_ = new WindowToolbar(space_, source);
			space_->layout()->addWidget(toolbar_);
		}

		obs_source_release(source);
	}

	QWidget *central_;
	QWidget *bar_;
	QWidget *space_;
	QWidget *icon_;
	QLabel *label_;

	/* OBS 切換來源時會直接刪掉這個元件，QPointer 會自動變回 nullptr */
	QPointer<WindowToolbar> toolbar_;
	bool scheduled_ = false;
};

QPointer<ToolbarHost> g_host;

void on_frontend_event(enum obs_frontend_event event, void *)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		if (!g_host) {
			auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
			g_host = main ? ToolbarHost::create(main) : nullptr;
			if (!g_host)
				PC_WARN("%s", LT_("PickCapture.Log.ToolbarUnavailable"));
		}
		break;

	case OBS_FRONTEND_EVENT_EXIT:
		/* 趁 libobs 還在的時候收乾淨 */
		delete g_host;
		break;

	default:
		break;
	}
}

} // namespace

void register_window_toolbar()
{
	obs_frontend_add_event_callback(on_frontend_event, nullptr);
}

} // namespace pc
