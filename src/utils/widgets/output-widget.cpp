#include "output-widget.hpp"
#include "../../docks/canvas-dock.hpp"
#include <algorithm>
#include <obs.hpp>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStyle>
#include <QTime>
#include <src/utils/color.hpp>
#include <src/utils/icon.hpp>
#include <src/utils/obs-websocket-api.h>
#include <src/utils/output-health.hpp>
#include <util/config-file.h>
#include <util/platform.h>

extern obs_data_t *current_profile_config;
extern bool isTwitchServer(QString outputServer);

#ifdef __APPLE__
static constexpr uint32_t APPLE_VIDEOTOOLBOX_SAFE_DIMENSION_ALIGNMENT = 8;

static uint32_t nearest_apple_videotoolbox_safe_dimension(uint32_t dimension)
{
	if (dimension < APPLE_VIDEOTOOLBOX_SAFE_DIMENSION_ALIGNMENT)
		return APPLE_VIDEOTOOLBOX_SAFE_DIMENSION_ALIGNMENT;
	return ((dimension + APPLE_VIDEOTOOLBOX_SAFE_DIMENSION_ALIGNMENT / 2) /
		APPLE_VIDEOTOOLBOX_SAFE_DIMENSION_ALIGNMENT) *
	       APPLE_VIDEOTOOLBOX_SAFE_DIMENSION_ALIGNMENT;
}
#endif

OutputWidget::OutputWidget(obs_data_t *output_data, QWidget *parent) : QFrame(parent), settings(output_data)
{
	obs_data_addref(settings);
	auto nameChars = obs_data_get_string(settings, "name");
	auto name = QString::fromUtf8(nameChars);

	setObjectName(name);
	setProperty("streaming", false);

	auto outputLayout = new QHBoxLayout;
	outputLayout->setContentsMargins(5, 0, 5, 0);
	outputLayout->setSpacing(0);

	outputButton = new QPushButton;
	outputButton->setMinimumHeight(30);
	outputButton->setObjectName(QStringLiteral("canvasOutput"));

	auto output_type = obs_data_get_string(settings, "type");
	if (output_type[0] == '\0' || strcmp(output_type, "stream") == 0) {
		auto endpoint = QString::fromUtf8(obs_data_get_string(settings, "stream_server"));
		auto platformIconLabel = new QLabel;
		auto platformIcon = getPlatformIconFromEndpoint(endpoint);

		platformIconLabel->setPixmap(platformIcon.pixmap(outputPlatformIconSize, outputPlatformIconSize));

		outputLayout->addWidget(platformIconLabel);
	}
	outputLayout->addWidget(new QLabel(name), 1);

	if (strcmp(output_type, "record") == 0) {
		outputButton->setIcon(create2StateIcon(":/aitum/media/recording.svg", ":/aitum/media/record.svg"));
		outputButton->setStyleSheet("QAbstractButton:checked{background: rgb(255,0,0);}");
		outputButton->setToolTip(QString::fromUtf8(obs_module_text("Record")));

		std::string splitName = "AitumStreamSuiteSplit";
		splitName += nameChars;
		std::string splitDescription = obs_frontend_get_locale_string("Basic.Main.SplitFile");
		splitDescription = splitDescription + " " + nameChars;

		splitHotkey = obs_hotkey_register_frontend(
			splitName.c_str(), splitDescription.c_str(),
			[](void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed) {
				UNUSED_PARAMETER(id);
				UNUSED_PARAMETER(hotkey);
				if (!pressed)
					return;
				auto this_ = (OutputWidget *)data;
				if (!this_->output)
					return;
				calldata_t cd = {0};
				proc_handler_t *ph = obs_output_get_proc_handler(this_->output);
				proc_handler_call(ph, "split", &cd);
				calldata_free(&cd);
			},
			this);

		auto split_hotkey = obs_data_get_array(settings, "split_hotkey");
		obs_hotkey_load(splitHotkey, split_hotkey);
		obs_data_array_release(split_hotkey);

		std::string chapterName = "AitumStreamSuiteChapter";
		chapterName += nameChars;
		std::string chapterDescription = obs_frontend_get_locale_string("Basic.Main.AddChapterMarker");
		chapterDescription = chapterDescription + " " + nameChars;

		chapterHotkey = obs_hotkey_register_frontend(
			chapterName.c_str(), chapterDescription.c_str(),
			[](void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed) {
				UNUSED_PARAMETER(id);
				UNUSED_PARAMETER(hotkey);
				if (!pressed)
					return;
				auto this_ = (OutputWidget *)data;
				if (!this_->output)
					return;
				calldata_t cd = {0};
				proc_handler_t *ph = obs_output_get_proc_handler(this_->output);
				proc_handler_call(ph, "add_chapter", &cd);
				calldata_free(&cd);
			},
			this);

		auto chapter_hotkey = obs_data_get_array(settings, "chapter_hotkey");
		obs_hotkey_load(chapterHotkey, chapter_hotkey);
		obs_data_array_release(chapter_hotkey);

		std::string pauseName = "AitumStreamSuitePause";
		pauseName += nameChars;
		std::string unpauseName = "AitumStreamSuiteUnpause";
		unpauseName += nameChars;

		std::string pauseDescription = obs_frontend_get_locale_string("Basic.Main.PauseRecording");
		pauseDescription = pauseDescription + " " + nameChars;
		std::string unpauseDescription = obs_frontend_get_locale_string("Basic.Main.UnpauseRecording");
		unpauseDescription = unpauseDescription + " " + nameChars;

		PauseHotkey = obs_hotkey_pair_register_frontend(
			pauseName.c_str(), pauseDescription.c_str(), unpauseName.c_str(), unpauseDescription.c_str(),
			[](void *data, obs_hotkey_pair_id id, obs_hotkey_t *hotkey, bool pressed) {
				UNUSED_PARAMETER(id);
				UNUSED_PARAMETER(hotkey);
				if (!pressed)
					return false;
				auto this_ = (OutputWidget *)data;
				if (this_->output && !obs_output_paused(this_->output)) {
					return obs_output_pause(this_->output, true);
				}
				return false;
			},
			[](void *data, obs_hotkey_pair_id id, obs_hotkey_t *hotkey, bool pressed) {
				UNUSED_PARAMETER(id);
				UNUSED_PARAMETER(hotkey);
				if (!pressed)
					return false;
				auto this_ = (OutputWidget *)data;
				if (this_->output && obs_output_paused(this_->output)) {
					return obs_output_pause(this_->output, false);
				}
				return false;
			},
			this, this);

		auto pause_hotkey = obs_data_get_array(settings, "pause_hotkey");
		auto unpause_hotkey = obs_data_get_array(settings, "unpause_hotkey");
		obs_hotkey_pair_load(PauseHotkey, pause_hotkey, unpause_hotkey);
		obs_data_array_release(pause_hotkey);
		obs_data_array_release(unpause_hotkey);

	} else if (strcmp(output_type, "backtrack") == 0) {
		outputButton->setStyleSheet(QString::fromUtf8(
			"QPushButton:checked{background: rgb(26,87,255);} QPushButton{ border-top-right-radius: 0; border-bottom-right-radius: 0; width: 32px; padding-left: 0px; padding-right: 0px;}"));

		auto replayEnable = new QCheckBox;
		auto testl = new QHBoxLayout;
		outputButton->setLayout(testl);
		testl->addWidget(replayEnable);
		outputButton->setToolTip(QString::fromUtf8(obs_module_text("Backtrack")));

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
		connect(replayEnable, &QCheckBox::checkStateChanged, [this, replayEnable] {
#else
		connect(replayEnable, &QCheckBox::stateChanged, [this, replayEnable] {
#endif
			if (replayEnable->isChecked() != outputButton->isChecked()) {
				outputButton->click();
			}
		});

		extraButton = new QPushButton;
		extraButton->setCheckable(true);
		extraButton->setIcon(create2StateIcon(":/aitum/media/backtrack_on.svg", ":/aitum/media/backtrack_off.svg"));
		extraButton->setStyleSheet(QString::fromUtf8(
			"QPushButton:checked{background: rgb(26,87,255);} QPushButton{min-width: 32px; padding-left: 0px; padding-right: 0px; border-top-left-radius: 0; border-bottom-left-radius: 0;}"));
		extraButton->setToolTip(QString::fromUtf8(obs_module_text("SaveBacktrack")));

		connect(extraButton, &QPushButton::clicked, [this] {
			calldata_t cd = {0};
			proc_handler_t *ph = obs_output_get_proc_handler(this->output);
			proc_handler_call(ph, "save", &cd);
			calldata_free(&cd);
		});

		connect(outputButton, &QPushButton::toggled, [this, replayEnable] {
			bool enabled = outputButton->isChecked();
			replayEnable->setChecked(enabled);
			extraButton->setChecked(enabled);
		});

		std::string ebName = "AitumStreamSuiteSaveBacktrack";
		ebName += nameChars;
		std::string ebDescription = obs_module_text("SaveBacktrack");
		ebDescription = ebDescription + " " + nameChars;

		extraHotkey = obs_hotkey_register_frontend(
			ebName.c_str(), ebDescription.c_str(),
			[](void *data, obs_hotkey_id id, obs_hotkey_t *hotkey, bool pressed) {
				UNUSED_PARAMETER(id);
				UNUSED_PARAMETER(hotkey);
				if (!pressed)
					return;
				auto this_ = (OutputWidget *)data;
				QMetaObject::invokeMethod(this_->extraButton, "click");
			},
			this);

		auto extra_hotkey = obs_data_get_array(settings, "extra_hotkey");
		obs_hotkey_load(extraHotkey, extra_hotkey);
		obs_data_array_release(extra_hotkey);

	} else if (strcmp(output_type, "virtual_cam") == 0) {
		outputButton->setIcon(create2StateIcon(":/aitum/media/virtual_cam_on.svg", ":/aitum/media/virtual_cam_off.svg"));
		outputButton->setStyleSheet("QAbstractButton:checked{background: rgb(192,128,0);}");
		outputButton->setToolTip(QString::fromUtf8(obs_module_text("VirtualCamera")));
	} else if (strcmp(output_type, "ffmpeg") == 0) {
		outputButton->setIcon(create2StateIcon(":/aitum/media/ffmpeg_on.svg", ":/aitum/media/ffmpeg_off.svg"));
		outputButton->setStyleSheet("QAbstractButton:checked{background: rgb(0,135,0);}");
		outputButton->setToolTip(QString::fromUtf8(obs_module_text("Ffmpeg")));
	} else {
		outputButton->setIcon(create2StateIcon(":/aitum/media/streaming.svg", ":/aitum/media/stream.svg"));
		outputButton->setStyleSheet("QAbstractButton:checked{background: rgb(0,210,153);}");
		outputButton->setToolTip(QString::fromUtf8(obs_module_text("Stream")));
	}
	outputButton->setCheckable(true);
	outputButton->setChecked(false);
	outputButton->setEnabled(obs_data_get_bool(settings, "enabled"));

	connect(outputButton, &QPushButton::clicked, [this]() {
		auto output_type = obs_data_get_string(settings, "type");
		if (outputButton->isChecked()) {
			blog(LOG_INFO, "[Aitum Stream Suite] start %s output clicked '%s'", output_type,
			     obs_data_get_string(settings, "name"));
			if (!StartOutput())
				outputButton->setChecked(false);
		} else {
			outputButton->setChecked(true); // A checkable button unchecks before clicked runs; restore the live state before any confirmation dialog so stop never flickers off and back on. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
			bool stop = true;

			if (output_type[0] == '\0' || strcmp(output_type, "stream") == 0) {
				bool warnBeforeStreamStop =
					config_get_bool(obs_frontend_get_user_config(), "BasicWindow", "WarnBeforeStoppingStream");
				if (warnBeforeStreamStop && isVisible()) {
					auto button = QMessageBox::question(
						this, QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStop.Title")),
						QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStop.Text")),
						QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
					if (button == QMessageBox::No)
						stop = false;
				}
			}
			if (stop) {
				blog(LOG_INFO, "[Aitum Stream Suite] stop %s output clicked '%s'", output_type,
				     obs_data_get_string(settings, "name"));
				SetStopping(true);

				obs_queue_task(
					OBS_TASK_GRAPHICS, [](void *param) { obs_output_stop((obs_output_t *)param); }, output,
					false);

			}
		}
	});

	setProperty("class", "output-frame");

	canvasLabel = new QLabel;
	UpdateCanvas();
	outputLayout->addWidget(canvasLabel, 1);
	if (extraButton) {
		auto l3 = new QHBoxLayout;
		l3->setContentsMargins(0, 0, 0, 0);
		l3->setSpacing(0);
		l3->addWidget(outputButton);
		l3->addWidget(extraButton);
		outputLayout->addLayout(l3);
	} else {
		outputLayout->addWidget(outputButton);
	}

	auto rows = new QVBoxLayout(this);
	rows->setContentsMargins(0, 0, 0, 0);
	rows->setSpacing(0);
	rows->addLayout(outputLayout);
	outputError = new QLabel;
	outputError->setObjectName(QStringLiteral("outputError"));
	outputError->setTextFormat(Qt::PlainText);
	outputError->setWordWrap(true);
	outputError->setMargin(5);
	outputError->hide();
	rows->addWidget(outputError);

	std::string startName = "AitumStreamSuiteStartOutput";
	startName += nameChars;
	std::string startDescription = obs_module_text("StartHotkey");
	startDescription = startDescription + " " + nameChars;
	std::string stopName = "AitumStreamSuiteStopOutput";
	stopName += nameChars;
	std::string stopDescription = obs_module_text("StopHotkey");
	stopDescription = stopDescription + " " + nameChars;

	StartStopHotkey = obs_hotkey_pair_register_frontend(
		startName.c_str(), startDescription.c_str(), stopName.c_str(), stopDescription.c_str(),
		[](void *data, obs_hotkey_pair_id id, obs_hotkey_t *hotkey, bool pressed) {
			UNUSED_PARAMETER(id);
			UNUSED_PARAMETER(hotkey);
			if (!pressed)
				return false;
			auto this_ = (OutputWidget *)data;
			if (!this_->output || !obs_output_active(this_->output)) {
				QMetaObject::invokeMethod(this_->outputButton, "click");
				return true;
			}
			return false;
		},
		[](void *data, obs_hotkey_pair_id id, obs_hotkey_t *hotkey, bool pressed) {
			UNUSED_PARAMETER(id);
			UNUSED_PARAMETER(hotkey);
			if (!pressed)
				return false;
			auto this_ = (OutputWidget *)data;
			if (this_->output && obs_output_active(this_->output)) {
				QMetaObject::invokeMethod(this_->outputButton, "click");
				return true;
			}
			return false;
		},
		this, this);

	auto start_hotkey = obs_data_get_array(output_data, "start_hotkey");
	auto stop_hotkey = obs_data_get_array(output_data, "stop_hotkey");
	obs_hotkey_pair_load(StartStopHotkey, start_hotkey, stop_hotkey);
	obs_data_array_release(start_hotkey);
	obs_data_array_release(stop_hotkey);

	connect(&activeTimer, &QTimer::timeout, this, [this] {
		if (stopping)
			return;
		auto t = QTime::fromMSecsSinceStartOfDay(startTime.msecsTo(QDateTime::currentDateTime()));
		auto button = extraButton ? extraButton : outputButton;
		if (IsStream() && output) {
			const auto elapsed = outputBitrateTimer.elapsed();
			if (elapsed >= 1000) {
				const auto outputBytes = obs_output_get_total_bytes(output);
				outputBitrateKbps = outputBytes >= lastOutputBytes
							? (double)(outputBytes - lastOutputBytes) * 8.0 / (double)elapsed
							: 0.0;
				lastOutputBytes = outputBytes;
				outputBitrateTimer.restart();
			}
			const auto health = GetOutputHealthStats(output);
			const auto bitrateMbps = QString::number(outputBitrateKbps / 1000.0, 'f', 1);
			const auto droppedPercentage = QString::number(health.dropped_percentage, 'f', 1);
			button->setText(QString::fromUtf8(obs_module_text("StreamHealthSummary"))
						.arg(bitrateMbps, droppedPercentage,
						     t.toString(t.hour() ? "hh:mm:ss" : "mm:ss"))); // Keep each output's transport health visible without pretending shared OBS CPU can be split by destination. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
			button->setToolTip(QString::fromUtf8(obs_module_text("OutputHealthTooltip"))
						   .arg(bitrateMbps, QString::number(health.dropped_frames),
							QString::number(health.total_frames), droppedPercentage,
							QString::number(health.congestion_percentage, 'f', 1)));
		} else {
			button->setText(t.toString(t.hour() ? "hh:mm:ss" : "mm:ss"));
		}
	});
}

OutputWidget::~OutputWidget()
{
	if (StartStopHotkey != OBS_INVALID_HOTKEY_PAIR_ID)
		obs_hotkey_pair_unregister(StartStopHotkey);
	if (PauseHotkey != OBS_INVALID_HOTKEY_PAIR_ID)
		obs_hotkey_pair_unregister(PauseHotkey);
	if (extraHotkey != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(extraHotkey);
	if (splitHotkey != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(splitHotkey);
	if (chapterHotkey != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(chapterHotkey);
	if (output) {
		signal_handler_t *signal = obs_output_get_signal_handler(output);
		signal_handler_disconnect(signal, "start", output_start, this);
		signal_handler_disconnect(signal, "stop", output_stop, this);
		signal_handler_disconnect(signal, "deactivate", output_deactivate, this);
		if (strcmp(obs_output_get_id(output), "virtualcam_output") == 0) {
			obs_output_set_media(output, obs_get_video(), obs_get_audio());
		}
		obs_output_release(output);
		output = nullptr;
	}
	obs_data_release(settings);
}

void OutputWidget::output_start(void *data, calldata_t *calldata)
{
	UNUSED_PARAMETER(calldata);
	auto this_ = (OutputWidget *)data;
	if (this_->onStarted) {
		this_->onStarted();
		this_->onStarted = nullptr;
	}
	QMetaObject::invokeMethod(
		this_->outputButton,
		[this_] {
			this_->SetStarting(false);
			this_->SetStopping(false);
			this_->ShowOutputError({});
			this_->outputButton->setChecked(true);
		},
		Qt::QueuedConnection);
}

void OutputWidget::replay_saved(void *data, calldata_t *calldata)
{
	UNUSED_PARAMETER(calldata);
	auto this_ = (OutputWidget *)data;
	QMetaObject::invokeMethod(this_->extraButton, [this_] {
		this_->startTime = QDateTime::currentDateTime();
		proc_handler_t *ph = obs_output_get_proc_handler(this_->output);
		if (!ph)
			return;
		QString path;
		calldata_t cd = {0};
		if (proc_handler_call(ph, "get_last_replay", &cd)) {
			const char *p = calldata_string(&cd, "path");
			if (p)
				path = QString::fromUtf8(p);
		}
		calldata_free(&cd);
		if (!path.isEmpty()) {
			const auto main_window = static_cast<QMainWindow *>(obs_frontend_get_main_window());
			if (!main_window) {
				return;
			}
			QMetaObject::invokeMethod(main_window, "RecordingFileChanged", Q_ARG(QString, path));
		}
	});
}

extern obs_websocket_vendor vendor;

void OutputWidget::output_stop(void *data, calldata_t *calldata)
{
	UNUSED_PARAMETER(calldata);
	auto this_ = (OutputWidget *)data;
	if (this_->onStarted) {
		const char *last_error = (const char *)calldata_ptr(calldata, "last_error");
		if (last_error)
			blog(LOG_WARNING, "[Aitum Stream Suite] failed to start '%s': %s", this_->objectName().toUtf8().constData(),
			     last_error);
		else
			blog(LOG_WARNING, "[Aitum Stream Suite] failed to start '%s'", this_->objectName().toUtf8().constData());

		this_->onStarted();
		this_->onStarted = nullptr;
	}
	const auto stopped = static_cast<obs_output_t *>(calldata_ptr(calldata, "output"));
	const auto code = calldata_int(calldata, "code");
	QMetaObject::invokeMethod(
		this_->outputButton,
		[this_, stopped, code] {
			if (this_->output && this_->output != stopped)
				return;
			this_->SetStarting(false);
			this_->SetStopping(false);
			this_->outputButton->setChecked(false);
			this_->ShowStopError(static_cast<int>(code));
		},
		Qt::QueuedConnection);

	if (this_->output) {
		const char *error = (const char *)calldata_ptr(calldata, "last_error");
		std::string last_error;
		if (error)
			last_error = error;
		const std::string output_name = obs_output_get_name(this_->output); // A failed RTMP output emits stop before its worker exits, so releasing it from this queued UI callback waits on that worker and freezes OBS; retain the inactive output until the next start or widget destruction. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
		QMetaObject::invokeMethod(
			this_->outputButton,
			[this_, last_error, code, output_name] {
				if (this_->output && strcmp(obs_output_get_id(this_->output), "virtualcam_output") == 0) {
					obs_output_set_media(this_->output, obs_get_video(), obs_get_audio());
				}
				blog(LOG_INFO, "[Aitum Stream Suite] output '%s' stopped with code %lld; retained for safe cleanup",
				     output_name.c_str(), (long long)code);
				if (vendor) {
					const auto d = obs_data_create();
					obs_data_set_string(d, "output", output_name.c_str());
					if (!last_error.empty())
						obs_data_set_string(d, "last_error", last_error.c_str());
					obs_data_set_int(d, "code", code);

					obs_websocket_vendor_emit_event(vendor, "stop_output", d);
					obs_data_release(d);
				}
			},
			Qt::QueuedConnection);
	}
}

void OutputWidget::output_deactivate(void *data, calldata_t *calldata)
{
	auto this_ = static_cast<OutputWidget *>(data);
	auto deactivated_output = static_cast<obs_output_t *>(calldata_ptr(calldata, "output"));
	if (!deactivated_output) {
		return;
	}

	obs_output_get_ref(deactivated_output);
	const std::string output_name = obs_output_get_name(deactivated_output);
	QMetaObject::invokeMethod(
		this_->outputButton,
		[this_, deactivated_output, output_name] {
			if (this_->output == deactivated_output) {
				this_->SetStarting(false);
				this_->SetStopping(false);
				if (obs_output_active(deactivated_output)) { // A reconnect deactivates the old capture before its retry thread starts; releasing the output here leaves that thread with freed state and crashes OBS in obs_output_actual_start. Retain the widget reference until reconnect succeeds or a real stop completes. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
					blog(LOG_INFO, "[Aitum Stream Suite] output '%s' deactivated while reconnecting; retained",
					     output_name.c_str());
					obs_output_release(deactivated_output);
					return;
				}
				auto signal = obs_output_get_signal_handler(deactivated_output);
				signal_handler_disconnect(signal, "start", output_start, this_);
				signal_handler_disconnect(signal, "stop", output_stop, this_);
				signal_handler_disconnect(signal, "deactivate", output_deactivate, this_);
				if (strcmp(obs_output_get_id(deactivated_output), "virtualcam_output") == 0) {
					obs_output_set_media(deactivated_output, obs_get_video(), obs_get_audio());
				}
				this_->output = nullptr;
				obs_output_release(deactivated_output); // The widget-owned reference is safe to release only after OBS deactivates the output; releasing it from the earlier stop signal can wait on the output worker and freeze OBS. This also releases inactive encoders so their canvas can be resized. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
				blog(LOG_INFO, "[Aitum Stream Suite] output '%s' deactivated and released", output_name.c_str());
			}
			obs_output_release(deactivated_output);
		},
		Qt::QueuedConnection);
}

// Keep the reason for a failed second stream visible on that row, even after
// the next stats refresh. Raw service errors can include private URLs. — GPT-6.3 Astra
void OutputWidget::ShowOutputError(const QString &message)
{
	waitingCanvas.clear();
	if (!message.isEmpty())
		outputError->setStyleSheet("QLabel#outputError { background: #592828; color: #fff1ee; border-radius: 3px; }");
	outputError->setText(message);
	outputError->setVisible(!message.isEmpty());
	outputButton->setAccessibleDescription(message);
}

void OutputWidget::ShowStopError(int code)
{
	if (code == OBS_OUTPUT_SUCCESS)
		return;
	const char *key = "OutputStoppedUnexpectedly";
	switch (code) {
	case OBS_OUTPUT_CONNECT_FAILED:
		key = "OutputConnectionFailed";
		break;
	case OBS_OUTPUT_INVALID_STREAM:
		key = "OutputRejected";
		break;
	case OBS_OUTPUT_DISCONNECTED:
		key = "OutputDisconnected";
		break;
	case OBS_OUTPUT_ENCODE_ERROR:
		key = "OutputEncoderFailed";
		break;
	case OBS_OUTPUT_NO_SPACE:
		key = "OutputDiskFull";
		break;
	}
	ShowOutputError(QString::fromUtf8(obs_module_text(key)).arg(code));
}

bool OutputWidget::StartOutput(bool automated)
{
	if (!settings || starting || stopping || obs_output_active(output))
		return false;
	if (!obs_data_get_bool(settings, "enabled")) { // Disabled destinations must stay out of Start All so an unfinished or invalid stream configuration cannot be started accidentally. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
		blog(LOG_INFO, "[Aitum Stream Suite] skipped disabled output '%s'", obs_data_get_string(settings, "name"));
		return false;
	}

	auto output_type = obs_data_get_string(settings, "type");
	if (!automated && (output_type[0] == '\0' || strcmp(output_type, "stream") == 0)) {

		bool warnBeforeStreamStart =
			config_get_bool(obs_frontend_get_user_config(), "BasicWindow", "WarnBeforeStartingStream");
		if (warnBeforeStreamStart && isVisible()) {
			auto button = QMessageBox::question(this,
							    QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStart.Title")),
							    QString::fromUtf8(obs_frontend_get_locale_string("ConfirmStart.Text")),
							    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
			if (button == QMessageBox::No)
				return false;
		}
	}

	ShowOutputError({});
	if (StartConfiguredOutput(automated))
		return true;
	if (outputError->text().isEmpty())
		ShowOutputError(QString::fromUtf8(obs_module_text("OutputStartFailed")));
	return false;
}

bool OutputWidget::StartConfiguredOutput(bool automated)
{
	const auto output_type = obs_data_get_string(settings, "type");
	const char *name = obs_data_get_string(settings, "name");
	if (output) {
		auto service = obs_output_get_service(output);
		obs_output_release(output);
		obs_service_release(service);
		output = nullptr;
	}

	if (strcmp(output_type, "virtual_cam") == 0) {
		const auto vco = obs_frontend_get_virtualcam_output();
		if (obs_output_active(vco)) {
			outputButton->setChecked(false);
			obs_output_release(vco);
			return false;
		}

		const char *canvas_name = obs_data_get_string(settings, "canvas");
		auto canvas = (!canvas_name || canvas_name[0] == '\0') ? obs_get_main_canvas()
								       : obs_get_canvas_by_name(canvas_name);
		if (!canvas)
			return false;

		signal_handler_t *signal = obs_output_get_signal_handler(vco);
		signal_handler_disconnect(signal, "start", output_start, this);
		signal_handler_disconnect(signal, "stop", output_stop, this);
		signal_handler_disconnect(signal, "deactivate", output_deactivate, this);
		signal_handler_connect(signal, "start", output_start, this);
		signal_handler_connect(signal, "stop", output_stop, this);
		signal_handler_connect(signal, "deactivate", output_deactivate, this);

		obs_output_set_media(vco, obs_canvas_get_video(canvas), obs_get_audio());
		SetStarting(true);
		if (!obs_output_start(vco)) {
			SetStarting(false);
			obs_canvas_release(canvas);
			return false;
		}
		output = vco;
		if (vendor) {
			const auto d = obs_data_create();
			obs_data_set_string(d, "output", name);
			obs_data_set_string(d, "canvas", obs_canvas_get_name(canvas));
			obs_websocket_vendor_emit_event(vendor, "start_output", d);
			obs_data_release(d);
		}
		obs_canvas_release(canvas);
		return true;
	} else if (strcmp(output_type, "ffmpeg") == 0) {

		const char *canvas_name = obs_data_get_string(settings, "canvas");
		auto canvas = (!canvas_name || canvas_name[0] == '\0') ? obs_get_main_canvas()
								       : obs_get_canvas_by_name(canvas_name);
		if (!canvas)
			return false;

		std::string output_name = "Aitum Stream Suite Output ";
		output_name += name;
		output = obs_output_create("ffmpeg_output", output_name.c_str(), nullptr, nullptr);
		if (!output) {
			obs_canvas_release(canvas);
			blog(LOG_WARNING, "[Aitum Stream Suite] failed to create ffmpeg output '%s'", name);
			return false;
		}

		OBSDataAutoRelease s = obs_data_create();
		OBSDataArrayAutoRelease audio_names = obs_data_array_create();
		for (size_t i = 0; i < MAX_AUDIO_MIXES; i++) {
			std::string cfg_name = "Track";
			cfg_name += std::to_string((int)i + 1);
			cfg_name += "Name";

			const char *audioName = config_get_string(obs_frontend_get_profile_config(), "AdvOut", cfg_name.c_str());
			OBSDataAutoRelease item = obs_data_create();
			if (audioName && audioName[0] != '\0')
				obs_data_set_string(item, "name", audioName);
			obs_data_array_push_back(audio_names, item);
		}
		obs_data_set_array(s, "audio_names", audio_names);
		if (obs_data_get_bool(settings, "save_file")) {
			std::string path = obs_data_get_string(settings, "directory");
			char lastChar = path.empty() ? '\0' : path.back();
			if (lastChar != '/' && lastChar != '\\')
				path += "/";
			auto extension = obs_data_get_string(settings, "extension");
			bool spaces = obs_data_get_bool(settings, "allow_spaces");
			auto format = obs_data_get_string(settings, "format");
			obs_data_set_string(s, "directory", path.c_str());
			obs_data_set_string(s, "path", path.c_str());
			obs_data_set_string(s, "format", format);
			obs_data_set_string(s, "extension", extension);
			obs_data_set_bool(s, "allow_spaces", spaces);
			obs_data_set_bool(s, "allow_overwrite", obs_data_get_bool(settings, "allow_overwrite"));
			obs_data_set_bool(s, "split_file", true);
			obs_data_set_int(s, "max_time_sec", obs_data_get_int(settings, "max_time_sec"));
			obs_data_set_int(s, "max_size_mb", obs_data_get_int(settings, "max_size_mb"));

			//ensure_directory_exists(strPath);

			auto filename = os_generate_formatted_filename(extension, spaces, format);
			path += filename;
			obs_data_set_string(s, "url", path.c_str());
			bfree(filename);
		} else {
			obs_data_set_string(s, "url", obs_data_get_string(settings, "url"));
		}

		obs_data_set_string(s, "format_name", obs_data_get_string(settings, "format_name"));
		obs_data_set_string(s, "format_mime_type", obs_data_get_string(settings, "format_mime_type"));
		obs_data_set_string(s, "muxer_settings", obs_data_get_string(settings, "muxer_settings"));
		obs_data_set_int(s, "gop_size", obs_data_get_int(settings, "gop_size"));
		obs_data_set_int(s, "video_bitrate", obs_data_get_int(settings, "video_bitrate"));
		obs_data_set_string(s, "video_encoder", obs_data_get_string(settings, "video_encoder"));
		obs_data_set_int(s, "video_encoder_id", obs_data_get_int(settings, "video_encoder_id"));
		obs_data_set_string(s, "video_settings", obs_data_get_string(settings, "video_settings"));
		obs_data_set_int(s, "audio_bitrate", obs_data_get_int(settings, "audio_bitrate"));
		obs_data_set_string(s, "audio_encoder", obs_data_get_string(settings, "audio_encoder"));
		obs_data_set_int(s, "audio_encoder_id", obs_data_get_int(settings, "audio_encoder_id"));
		obs_data_set_string(s, "audio_settings", obs_data_get_string(settings, "audio_settings"));
		if (obs_data_get_bool(settings, "rescale")) {
			obs_data_set_int(s, "scale_width", obs_data_get_int(settings, "scale_width"));
			obs_data_set_int(s, "scale_height", obs_data_get_int(settings, "scale_height"));
		}

		size_t aMixes = obs_data_get_int(settings, "audio_mixes");
		obs_output_set_mixers(output, aMixes);
		obs_output_set_media(output, obs_canvas_get_video(canvas), obs_get_audio());
		obs_canvas_release(canvas);

		obs_output_update(output, s);

		signal_handler_t *signal = obs_output_get_signal_handler(output);
		signal_handler_disconnect(signal, "start", output_start, this);
		signal_handler_disconnect(signal, "stop", output_stop, this);
		signal_handler_disconnect(signal, "deactivate", output_deactivate, this);
		signal_handler_connect(signal, "start", output_start, this);
		signal_handler_connect(signal, "stop", output_stop, this);
		signal_handler_connect(signal, "deactivate", output_deactivate, this);

		SetStarting(true);
		if (!obs_output_start(output)) {
			SetStarting(false);
			obs_output_release(output);
			output = nullptr;
			return false;
		}

		if (vendor) {
			const auto d = obs_data_create();
			obs_data_set_string(d, "output", name);
			obs_websocket_vendor_emit_event(vendor, "start_output", d);
			obs_data_release(d);
		}
		return true;
	}

	std::vector<OBSEncoderAutoRelease> vencs;
	std::vector<OBSEncoderAutoRelease> aencs;

	bool is_record = (strcmp(output_type, "record") == 0 || strcmp(output_type, "backtrack") == 0);
	auto advanced = obs_data_get_bool(settings, "advanced");
	OBSDataArrayAutoRelease video_encoders = obs_data_get_array(settings, "video_encoders");
	const auto count = obs_data_array_count(video_encoders);
	for (size_t i = 0; i < (count ? count : 1); ++i) {
		OBSDataAutoRelease item = count ? obs_data_array_item(video_encoders, i) : nullptr;
		auto encoder = GetVideoEncoder(count ? item.Get() : settings, advanced, is_record, name, automated);
		if (!encoder) {
			if (outputError->text().isEmpty())
				ShowOutputError(QString::fromUtf8(obs_module_text("NoVideoEncoder")));
			return false;
		}
		vencs.emplace_back(encoder);
	}

	if (advanced) {
		auto aenc_name = obs_data_get_string(settings, "audio_encoder");
		if (!aenc_name || aenc_name[0] == '\0') {
			//use main encoder
			obs_output_t *main_output = nullptr;
			if (is_record) {
				main_output = obs_frontend_get_replay_buffer_output();
				if (main_output && !obs_output_active(main_output)) {
					obs_output_release(main_output);
					main_output = nullptr;
				}
				if (!main_output)
					main_output = obs_frontend_get_recording_output();
				if (main_output && !obs_output_active(main_output)) {
					obs_output_release(main_output);
					main_output = nullptr;
				}
			}
			if (!main_output)
				main_output = obs_frontend_get_streaming_output();

			if (!obs_output_active(main_output)) {
				obs_output_release(main_output);
				blog(LOG_WARNING, "[Aitum Stream Suite] failed to start output '%s' because main was not started",
				     name);
				if (!automated)
					QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputNotActive")),
							     QString::fromUtf8(obs_module_text("MainOutputNotActive")));
				return false;
			}
			auto aenc = obs_output_get_audio_encoder(main_output, 0);
			if (aenc)
				obs_encoder_get_ref(aenc);
			obs_output_release(main_output);
			if (!aenc) {
				blog(LOG_WARNING,
				     "[Aitum Stream Suite] failed to start output '%s' because audio encoder was not found", name);
				if (!automated)
					QMessageBox::warning(this,
							     QString::fromUtf8(obs_module_text("MainOutputEncoderIndexNotFound")),
							     QString::fromUtf8(obs_module_text("MainOutputEncoderIndexNotFound")));
				return false;
			}
			aencs.emplace_back(aenc);
		} else {
			auto streamServer = QString::fromUtf8(obs_data_get_string(settings, "stream_server"));
			if (is_record || streamServer.startsWith("srt://", Qt::CaseInsensitive) ||
			    streamServer.startsWith("rist://", Qt::CaseInsensitive)) {
				auto tracks = obs_data_get_int(settings, "audio_tracks");
				if (!tracks)
					tracks = 1;

				for (size_t i = 0; i < MAX_AUDIO_MIXES; i++) {
					if ((tracks & (1ll << i)) == 0)
						continue;
					obs_data_t *s = nullptr;
					auto aes = obs_data_get_obj(settings, "audio_encoder_settings");
					if (aes) {
						s = obs_data_create();
						obs_data_apply(s, aes);
						obs_data_release(aes);
					}

					std::string audio_encoder_name = "Aitum Stream Suite Audio ";
					audio_encoder_name += name;
					audio_encoder_name += " ";
					audio_encoder_name += std::to_string(i + 1);
					auto aenc = obs_audio_encoder_create(aenc_name, audio_encoder_name.c_str(), s, i, nullptr);
					obs_data_release(s);
					obs_encoder_set_audio(aenc, obs_get_audio());
					aencs.emplace_back(aenc);
				}
			} else {

				obs_data_t *s = nullptr;
				auto aes = obs_data_get_obj(settings, "audio_encoder_settings");
				if (aes) {
					s = obs_data_create();
					obs_data_apply(s, aes);
				}

				std::string audio_encoder_name = "Aitum Stream Suite Audio ";
				audio_encoder_name += name;
				auto audio_track = obs_data_get_int(settings, "audio_track");
				auto aenc =
					obs_audio_encoder_create(aenc_name, audio_encoder_name.c_str(), s, audio_track, nullptr);
				obs_data_release(s);
				obs_encoder_set_audio(aenc, obs_get_audio());
				aencs.emplace_back(aenc);

				obs_data_set_default_int(settings, "vod_track", -1);
				auto vod_track = obs_data_get_int(settings, "vod_track");
				if (vod_track >= 0 && vod_track != audio_track &&
				    (config_get_bool(obs_frontend_get_user_config(), "General", "EnableCustomServerVodTrack") ||
				     isTwitchServer(streamServer))) {
					if (aes) {
						s = obs_data_create();
						obs_data_apply(s, aes);
					}
					audio_encoder_name = "Aitum Stream Suite VOD Audio ";
					audio_encoder_name += name;
					aenc = obs_audio_encoder_create(aenc_name, audio_encoder_name.c_str(), s, vod_track,
									nullptr);
					obs_data_release(s);
					obs_encoder_set_audio(aenc, obs_get_audio());
					aencs.emplace_back(aenc);
				}
				obs_data_release(aes);
			}
		}
	} else {
		if (aencs.empty()) {
			obs_output_t *main_output = nullptr;
			if (is_record) {
				main_output = obs_frontend_get_replay_buffer_output();
				if (main_output && !obs_output_active(main_output)) {
					obs_output_release(main_output);
					main_output = nullptr;
				}
				if (!main_output)
					main_output = obs_frontend_get_recording_output();
				if (main_output && !obs_output_active(main_output)) {
					obs_output_release(main_output);
					main_output = nullptr;
				}
				if (!main_output)
					main_output = obs_frontend_get_streaming_output();

				for (size_t idx = 0; idx < MAX_OUTPUT_AUDIO_ENCODERS; idx++) {
					auto aenc = main_output ? obs_output_get_audio_encoder(main_output, idx) : nullptr;
					if (aenc) {
						obs_encoder_get_ref(aenc);
						aencs.emplace_back(aenc);
					}
				}
			} else {
				main_output = obs_frontend_get_streaming_output();
				auto aenc = main_output ? obs_output_get_audio_encoder(main_output, 0) : nullptr;
				if (aenc) {
					obs_encoder_get_ref(aenc);
					aencs.emplace_back(aenc);
				}
			}

			obs_output_release(main_output);
		}
		if (!vencs.empty() && aencs.empty()) {
			if (is_record) {
				for (size_t i = 0; i < MAX_AUDIO_MIXES; i++) {
					std::string audio_encoder_name = "Aitum Stream Suite Audio ";
					audio_encoder_name += name;
					audio_encoder_name += " ";
					audio_encoder_name += std::to_string(i);
					auto aenc = obs_audio_encoder_create("ffmpeg_aac", audio_encoder_name.c_str(), nullptr, i,
									     nullptr);
					obs_encoder_set_audio(aenc, obs_get_audio());
					aencs.emplace_back(aenc);
				}
			} else {
				std::string audio_encoder_name = "Aitum Stream Suite Audio ";
				audio_encoder_name += name;
				auto aenc = obs_audio_encoder_create("ffmpeg_aac", audio_encoder_name.c_str(), nullptr, 0, nullptr);
				obs_encoder_set_audio(aenc, obs_get_audio());
				aencs.emplace_back(aenc);
			}
		}
	}

	if (aencs.empty() || std::any_of(aencs.begin(), aencs.end(), [](const auto &enc) { return !enc.Get(); })) {
		blog(LOG_WARNING, "[Aitum Stream Suite] Failed to start '%s', no audio encoder found", name);
		ShowOutputError(QString::fromUtf8(obs_module_text("NoAudioEncoder")));
		return false;
	}

	if (is_record) {
		std::string filenameFormat = obs_data_get_string(settings, "filename");
		if (filenameFormat.empty()) {
			filenameFormat = "%CCYY-%MM-%DD %hh-%mm-%ss";
			filenameFormat += " ";
			QString safeName = QString::fromUtf8(name);
#ifdef __APPLE__
			safeName.replace(QRegularExpression("[:]"), "");
#elif defined(_WIN32)
			safeName.replace(QRegularExpression("[<>:\"\\|\\?\\*]"), "");
#else
			// TODO: Add filtering for other platforms
#endif
			filenameFormat += safeName.toStdString();
		}
		auto format = obs_data_get_string(settings, "format");
		if (format[0] == '\0')
			format = "hybrid_mp4";
		std::string ext = format;
		if (ext == "fragmented_mp4" || ext == "hybrid_mp4")
			ext = "mp4";
		else if (ext == "fragmented_mov" || ext == "hybrid_mov")
			ext = "mov";
		else if (ext == "hls")
			ext = "m3u8";
		else if (ext == "mpegts")
			ext = "ts";

		char *filename = os_generate_formatted_filename(ext.c_str(), true, filenameFormat.c_str());

		auto dir = obs_data_get_string(settings, "path");
		char path[512];
		if (dir[0] != '\0') {
			snprintf(path, 512, "%s/%s", dir, filename);
			ensure_directory(path);
		} else {
			snprintf(path, 512, "%s", filename);
		}
		bfree(filename);

		std::string output_name = "Aitum Stream Suite Output ";
		output_name += name;
		const char *output_id = "ffmpeg_muxer";
		if (strcmp(output_type, "backtrack") == 0)
			output_id = "replay_buffer";
		else if (strcmp(format, "hybrid_mp4") == 0)
			output_id = "mp4_output";
		else if (strcmp(format, "hybrid_mov") == 0)
			output_id = "mov_output";
		else if (strcmp(format, "flv") == 0)
			output_id = "flv_output";

		output = obs_output_create(output_id, output_name.c_str(), nullptr, nullptr);
		if (!output)
			return false;

		auto ps = obs_data_create();
		obs_data_set_string(ps, "path", path);
		obs_data_set_string(ps, "directory", dir);
		obs_data_set_string(ps, "format", filenameFormat.c_str());
		obs_data_set_string(ps, "extension", ext.c_str());
		obs_data_set_bool(ps, "split_file", true);
		auto max_size = obs_data_get_int(settings, "max_size_mb");
		obs_data_set_int(ps, "max_size_mb", max_size > 0 ? max_size : 0);
		auto max_sec = obs_data_get_int(settings, "max_time_sec");
		obs_data_set_int(ps, "max_time_sec", max_sec > 0 ? max_sec : 0);
		obs_output_update(output, ps);
		obs_data_release(ps);
	} else {

		auto server = obs_data_get_string(settings, "stream_server");
		if (!server || !strlen(server)) {
			server = obs_data_get_string(settings, "server");
			if (server && strlen(server))
				obs_data_set_string(settings, "stream_server", server);
		}
		bool whip = strstr(server, "whip") != nullptr;
		auto s = obs_data_create();
		obs_data_set_string(s, "server", server);
		auto key = obs_data_get_string(settings, "stream_key");
		if (!key || !strlen(key)) {
			key = obs_data_get_string(settings, "key");
			if (key && strlen(key))
				obs_data_set_string(settings, "stream_key", key);
		}
		if (whip) {
			obs_data_set_string(s, "bearer_token", key);
		} else {
			obs_data_set_string(s, "key", key);
		}
		//use_auth
		//username
		//password
		std::string service_name = "aitum_stream_suite_service_";
		service_name += name;
		auto service = obs_service_create(whip ? "whip_custom" : "rtmp_custom", service_name.c_str(), s, nullptr);
		obs_data_release(s);

		if (!service)
			return false;
		const char *type = obs_service_get_preferred_output_type(service);
		if (!type) {
			type = "rtmp_output";
			if (strncmp(server, "ftl", 3) == 0) {
				type = "ftl_output";
			} else if (strncmp(server, "rtmp", 4) != 0) {
				type = "ffmpeg_mpegts_muxer";
			}
		}
		std::string output_name = "Aitum Stream Suite Output ";
		output_name += name;
		output = obs_output_create(type, output_name.c_str(), nullptr, nullptr);
		if (!output) {
			obs_service_release(service);
			return false;
		}
		obs_output_set_service(output, service);

		bool customDelay = obs_data_get_bool(settings, "custom_delay");
		if (customDelay) {
			auto delaySec = (uint32_t)obs_data_get_int(settings, "delay_sec");
			bool preserveDelay = obs_data_get_bool(settings, "delay_preserve");
			obs_output_set_delay(output, delaySec, preserveDelay ? OBS_OUTPUT_DELAY_PRESERVE : 0);
		}

		config_t *config = obs_frontend_get_profile_config();
		if (config) {
			obs_data_t *output_settings = obs_data_create();
			obs_data_set_string(output_settings, "bind_ip", config_get_string(config, "Output", "BindIP"));
			obs_data_set_string(output_settings, "ip_family", config_get_string(config, "Output", "IPFamily"));
			obs_output_update(output, output_settings);
			obs_data_release(output_settings);

			if (!customDelay) {
				bool useDelay = config_get_bool(config, "Output", "DelayEnable");
				auto delaySec = (uint32_t)config_get_int(config, "Output", "DelaySec");
				bool preserveDelay = config_get_bool(config, "Output", "DelayPreserve");
				obs_output_set_delay(output, useDelay ? delaySec : 0,
						     preserveDelay ? OBS_OUTPUT_DELAY_PRESERVE : 0);
			}
		}
	}

	signal_handler_t *signal = obs_output_get_signal_handler(output);
	signal_handler_disconnect(signal, "start", output_start, this);
	signal_handler_disconnect(signal, "stop", output_stop, this);
	signal_handler_disconnect(signal, "deactivate", output_deactivate, this);
	if (extraButton)
		signal_handler_disconnect(signal, "saved", replay_saved, this);
	signal_handler_connect(signal, "start", output_start, this);
	signal_handler_connect(signal, "stop", output_stop, this);
	signal_handler_connect(signal, "deactivate", output_deactivate, this);
	if (extraButton)
		signal_handler_connect(signal, "saved", replay_saved, this);

	for (size_t i = 0; i < vencs.size(); i++) {
		obs_output_set_video_encoder2(output, vencs[i], i);
	}

	for (size_t i = 0; i < aencs.size(); i++) {
		obs_output_set_audio_encoder(output, aencs[i], i);
	}

	SetStarting(true);
	if (!obs_output_start(output)) {
		SetStarting(false);
		auto service = obs_output_get_service(output);
		blog(LOG_WARNING, "[Aitum++] OBS could not start '%s'", name);
		obs_output_release(output);
		obs_service_release(service);
		output = nullptr;
		return false;
	}
	if (vendor) {
		const auto d = obs_data_create();
		obs_data_set_string(d, "output", name);
		obs_websocket_vendor_emit_event(vendor, "start_output", d);
		obs_data_release(d);
	}
	return true;
}

obs_encoder_t *OutputWidget::GetVideoEncoder(obs_data_t *settings, bool advanced, bool is_record, const char *output_name,
					     bool automated)
{
	if (!settings)
		return nullptr;
	const char *canvas_name = obs_data_get_string(settings, "canvas");
	OBSCanvasAutoRelease canvas = (!canvas_name || !*canvas_name) ? obs_get_main_canvas() : obs_get_canvas_by_name(canvas_name);
	if (!canvas || obs_canvas_removed(canvas)) {
		blog(LOG_WARNING, "[Aitum Stream Suite] canvas '%s' not found", canvas_name);
		ShowOutputError(QString::fromUtf8(obs_module_text("CanvasNotFound")));
		return nullptr;
	}

	// Missing video used to turn 0x0 into an 8x8 Twitch encoder with no media.
	// Keep the selected canvas alive through encoder setup. — GPT-6.3 Astra
	if (!CanvasDock::EnsureOutputVideo(canvas)) {
		const bool busy = obs_video_active();
		const auto key = busy ? "OutputCanvasBusy" : "OutputCanvasUnavailable";
		ShowOutputError(QString::fromUtf8(obs_module_text(key)).arg(QString::fromUtf8(obs_canvas_get_name(canvas))));
		if (busy)
			waitingCanvas = obs_canvas_get_uuid(canvas);
		blog(LOG_WARNING, "[Aitum++] Cannot start '%s': no usable video for canvas '%s'", output_name, canvas_name);
		return nullptr;
	}
	OBSCanvasAutoRelease main_canvas = obs_get_main_canvas();
	bool main = canvas.Get() == main_canvas.Get();

	obs_encoder_t *venc = nullptr;
	if (advanced) {
		auto output_video_encoder_name = obs_data_get_string(settings, "output_video_encoder");
		if (output_video_encoder_name && output_video_encoder_name[0] != '\0' &&
		    (!main || strcmp(output_video_encoder_name, "MainEncoder") != 0)) {
			std::string other_output_name = "Aitum Stream Suite Output ";
			other_output_name += output_video_encoder_name;
			auto other_output = obs_get_output_by_name(other_output_name.c_str());
			if (other_output) {
				venc = obs_output_get_video_encoder(other_output);
				obs_output_release(other_output);
			}
			if (!venc) {
				blog(LOG_WARNING, "[Aitum Stream Suite] failed to start output '%s' because '%s' was not started",
				     output_name, output_video_encoder_name);
				if (!automated)
					QMessageBox::warning(this, QString::fromUtf8(obs_module_text("OtherOutputNotActive")),
							     QString::fromUtf8(obs_module_text("OtherOutputNotActive")));
				return nullptr;
			} else {
				obs_encoder_get_ref(venc);
			}
		} else {
			auto venc_name = obs_data_get_string(settings, "video_encoder");
			if (!venc_name || venc_name[0] == '\0') {
				if (main) {
					//use main encoder
					obs_output_t *main_output = nullptr;
					if (is_record) {
						main_output = obs_frontend_get_replay_buffer_output();
						if (main_output && !obs_output_active(main_output)) {
							obs_output_release(main_output);
							main_output = nullptr;
						}
						if (!main_output)
							main_output = obs_frontend_get_recording_output();
						if (main_output && !obs_output_active(main_output)) {
							obs_output_release(main_output);
							main_output = nullptr;
						}
					}
					if (!main_output)
						main_output = obs_frontend_get_streaming_output();

					if (!obs_output_active(main_output)) {
						obs_output_release(main_output);
						blog(LOG_WARNING,
						     "[Aitum Stream Suite] failed to start output '%s' because main was not started",
						     output_name);
						if (!automated)
							QMessageBox::warning(
								this, QString::fromUtf8(obs_module_text("MainOutputNotActive")),
								QString::fromUtf8(obs_module_text("MainOutputNotActive")));
						return nullptr;
					}
					auto vei = (int)obs_data_get_int(settings, "video_encoder_index");
					venc = obs_output_get_video_encoder2(main_output, vei);
					obs_output_release(main_output);
					if (!venc) {
						blog(LOG_WARNING,
						     "[Aitum Stream Suite] failed to start output '%s' because encoder index %d was not found",
						     output_name, vei);
						if (!automated)
							QMessageBox::warning(this,
									     QString::fromUtf8(obs_module_text(
										     "MainOutputEncoderIndexNotFound")),
									     QString::fromUtf8(obs_module_text(
										     "MainOutputEncoderIndexNotFound")));
						return nullptr;
					} else {
						obs_encoder_get_ref(venc);
					}
				} else {
					//default encoder
					std::pair<obs_encoder_t **, video_t *> d = {&venc, obs_canvas_get_video(canvas)};
					obs_enum_outputs(
						[](void *param, obs_output_t *output) {
							uint32_t has_flags = OBS_OUTPUT_VIDEO |
									     OBS_OUTPUT_ENCODED; //| OBS_OUTPUT_SERVICE;
							uint32_t flags = obs_output_get_flags(output);
							if ((flags & has_flags) != has_flags)
								return true;

							std::pair<obs_encoder_t **, video_t *> *d =
								(std::pair<obs_encoder_t **, video_t *> *)param;

							for (size_t idx = 0; idx < MAX_OUTPUT_VIDEO_ENCODERS; idx++) {
								auto enc = obs_output_get_video_encoder2(output, idx);
								if (enc && obs_encoder_video(enc) == d->second) {
									*d->first = enc;
									return false;
								}
							}
							return true;
						},
						&d);

					if (!venc) {
						auto videoEncoderIds = {"obs_nvenc_h264_tex", "jim_nvenc", "ffmpeg_nvenc",
									"obs_qsv11_v2", "h264_texture_amf"};
						const char *vencid = "obs_x264";
						for (auto &videoEncoderId : videoEncoderIds) {
							if (EncoderAvailable(videoEncoderId)) {
								vencid = videoEncoderId;
								break;
							}
						}
						std::string venc_name = "Aitum Stream Suite Video ";
						venc_name += output_name;
						venc_name += " ";
						venc_name += obs_canvas_get_name(canvas);
						venc = obs_video_encoder_create(vencid, venc_name.c_str(), nullptr, nullptr);
						if (!venc)
							return nullptr;
						obs_encoder_set_video(venc, obs_canvas_get_video(canvas));
						auto video_settings = obs_data_create();
						obs_data_set_string(video_settings, "rate_control", "CBR");
						obs_data_set_int(video_settings, "bitrate", 6000);
						obs_encoder_update(venc, video_settings);
						obs_data_release(video_settings);
					} else {
						obs_encoder_get_ref(venc);
					}
				}
			} else {
				obs_data_t *s = nullptr;
				auto ves = obs_data_get_obj(settings, "video_encoder_settings");
				if (ves) {
					s = obs_data_create();
					obs_data_apply(s, ves);
					obs_data_release(ves);
				}
				std::string video_encoder_name = "Aitum Stream Suite Video ";
				video_encoder_name += output_name;
				video_encoder_name += " ";
				video_encoder_name += obs_canvas_get_name(canvas);
				venc = obs_video_encoder_create(venc_name, video_encoder_name.c_str(), s, nullptr);
				obs_data_release(s);
				if (!venc)
					return nullptr;
				obs_encoder_set_video(venc, obs_canvas_get_video(canvas));
				auto divisor = obs_data_get_int(settings, "frame_rate_divisor");
				if (divisor > 1)
					obs_encoder_set_frame_rate_divisor(venc, (uint32_t)divisor);

				bool scale = obs_data_get_bool(settings, "scale");
				uint32_t scale_width = (uint32_t)obs_data_get_int(settings, "width");
				uint32_t scale_height = (uint32_t)obs_data_get_int(settings, "height");
#ifdef __APPLE__
				if (strcmp(venc_name, "com.apple.videotoolbox.videoencoder.ave.avc") == 0) {
					const uint32_t requested_width = scale ? scale_width : obs_encoder_get_width(venc);
					const uint32_t requested_height = scale ? scale_height : obs_encoder_get_height(venc);
					if (!requested_width || !requested_height) {
						obs_encoder_release(venc);
						return nullptr;
					}
					const uint32_t safe_width = nearest_apple_videotoolbox_safe_dimension(requested_width);
					const uint32_t safe_height = nearest_apple_videotoolbox_safe_dimension(requested_height);
					if (safe_width != requested_width || safe_height != requested_height) {
						scale = true;
						scale_width = safe_width;
						scale_height = safe_height;
						blog(LOG_WARNING,
						     "[Aitum++] Apple VT H264 output '%s' aligned from %ux%u to %ux%u to prevent diagonal row-stride corruption",
						     output_name, requested_width, requested_height, safe_width, safe_height); // A 1670x1080 extra canvas produced diagonally sheared Twitch and Kick frames while the main recording stayed clean; scaling the encoder to 1672x1080 keeps hardware encoding and prevents that OBS multi-canvas row-stride failure. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
					}
				}
#endif
				if (scale) {
					obs_encoder_set_scaled_size(venc, scale_width, scale_height);
					obs_encoder_set_gpu_scale_type(venc,
								       (obs_scale_type)obs_data_get_int(settings, "scale_type"));
				}

				enum video_format video_format = (enum video_format)obs_data_get_int(settings, "color_format");
				obs_encoder_set_preferred_video_format(venc, video_format);

				enum video_colorspace colorspace = (enum video_colorspace)obs_data_get_int(settings, "color_space");
				obs_encoder_set_preferred_color_space(venc, colorspace);

				enum video_range_type range = (enum video_range_type)obs_data_get_int(settings, "color_range");
				obs_encoder_set_preferred_range(venc, range);
			}
		}
	} else {
		std::pair<obs_encoder_t **, video_t *> d = {&venc, obs_canvas_get_video(canvas)};
		obs_enum_outputs(
			[](void *param, obs_output_t *output) {
				uint32_t has_flags = OBS_OUTPUT_VIDEO | OBS_OUTPUT_ENCODED; //| OBS_OUTPUT_SERVICE;
				uint32_t flags = obs_output_get_flags(output);
				if ((flags & has_flags) != has_flags)
					return true;

				std::pair<obs_encoder_t **, video_t *> *d = (std::pair<obs_encoder_t **, video_t *> *)param;

				for (size_t idx = 0; idx < MAX_OUTPUT_VIDEO_ENCODERS; idx++) {
					auto enc = obs_output_get_video_encoder2(output, idx);
					if (enc && obs_encoder_video(enc) == d->second) {
						*d->first = enc;
						return false;
					}
				}
				return true;
			},
			&d);

		if (!venc && main) {
			obs_output_t *main_output = nullptr;
			if (is_record) {
				main_output = obs_frontend_get_replay_buffer_output();
				if (main_output && !obs_output_active(main_output)) {
					obs_output_release(main_output);
					main_output = nullptr;
				}
				if (!main_output)
					main_output = obs_frontend_get_recording_output();
				if (main_output && !obs_output_active(main_output)) {
					obs_output_release(main_output);
					main_output = nullptr;
				}
			}
			if (!main_output)
				main_output = obs_frontend_get_streaming_output();
			venc = obs_output_active(main_output) ? obs_output_get_video_encoder(main_output) : nullptr;
			if (venc)
				obs_encoder_get_ref(venc);
			obs_output_release(main_output);
			if (!venc) {
				blog(LOG_WARNING, "[Aitum Stream Suite] failed to start output '%s' because main was not started",
				     output_name);
				if (!automated)
					QMessageBox::warning(this, QString::fromUtf8(obs_module_text("MainOutputNotActive")),
							     QString::fromUtf8(obs_module_text("MainOutputNotActive")));
				return nullptr;
			}
		} else if (!venc) {
			auto videoEncoderIds = {"obs_nvenc_h264_tex", "jim_nvenc", "ffmpeg_nvenc", "obs_qsv11_v2",
						"h264_texture_amf"};
			const char *vencid = "obs_x264";
			for (auto &videoEncoderId : videoEncoderIds) {
				if (EncoderAvailable(videoEncoderId)) {
					vencid = videoEncoderId;
					break;
				}
			}
			std::string venc_name = "Aitum Stream Suite Video ";
			venc_name += output_name;
			venc_name += " ";
			venc_name += obs_canvas_get_name(canvas);
			venc = obs_video_encoder_create(vencid, venc_name.c_str(), nullptr, nullptr);
			if (!venc)
				return nullptr;
			obs_encoder_set_video(venc, obs_canvas_get_video(canvas));
			auto video_settings = obs_data_create();
			obs_data_set_string(video_settings, "rate_control", "CBR");
			obs_data_set_int(video_settings, "bitrate", 6000);
			obs_encoder_update(venc, video_settings);
			obs_data_release(video_settings);
		}
	}

	return venc;
}

bool OutputWidget::EncoderAvailable(const char *encoder)
{
	const char *val;
	int i = 0;

	while (obs_enum_encoder_types(i++, &val))
		if (strcmp(val, encoder) == 0)
			return true;

	return false;
}

void OutputWidget::CheckCanvasRecovery()
{
	if (waitingCanvas.isEmpty())
		return;
	OBSCanvasAutoRelease canvas = obs_get_canvas_by_uuid(waitingCanvas.constData());
	if (!canvas || obs_canvas_removed(canvas)) {
		ShowOutputError(QString::fromUtf8(obs_module_text("CanvasNotFound")));
	} else if (CanvasDock::EnsureOutputVideo(canvas, true)) {
		ShowOutputError(QString::fromUtf8(obs_module_text("OutputCanvasReady")));
		outputError->setStyleSheet("QLabel#outputError { background: #104838; color: #edfff7; border-radius: 3px; }");
	} else if (!obs_video_active()) {
		ShowOutputError(QString::fromUtf8(obs_module_text("OutputCanvasUnavailable"))
					.arg(QString::fromUtf8(obs_canvas_get_name(canvas))));
	}
}

void OutputWidget::CheckActive()
{
	CheckCanvasRecovery();
	bool active = obs_output_active(output);
	if (starting && !active)
		return;
	if (starting)
		SetStarting(false);
	if (stopping && active)
		return;
	if (stopping)
		SetStopping(false);
	const auto streaming = active && IsStream();
	if (property("streaming").toBool() != streaming) {
		setProperty("streaming", streaming);
		style()->unpolish(this);
		style()->polish(this);
		update(); // A live destination must colour the whole row so an unnoticed stream is obvious; recording rows deliberately keep their existing treatment. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
	}
	if (outputButton->isChecked() != active)
		outputButton->setChecked(active);
	if (activeTimer.isActive() != active) {
		if (active) {
			startTime = QDateTime::currentDateTime();
			lastOutputBytes = obs_output_get_total_bytes(output);
			outputBitrateKbps = 0.0;
			outputBitrateTimer.start();
			activeTimer.start(500);
		} else {
			activeTimer.stop();
			outputBitrateTimer.invalidate();
			lastOutputBytes = 0;
			outputBitrateKbps = 0.0;
			if (IsStream())
				outputButton->setToolTip(QString::fromUtf8(obs_module_text("Stream")));
			if (extraButton)
				extraButton->setText("");
			else
				outputButton->setText("");
		}
	}
}

void OutputWidget::SaveSettings()
{
	if (StartStopHotkey != OBS_INVALID_HOTKEY_PAIR_ID) {
		obs_data_array_t *start_hotkey = nullptr;
		obs_data_array_t *stop_hotkey = nullptr;
		obs_hotkey_pair_save(StartStopHotkey, &start_hotkey, &stop_hotkey);
		obs_data_set_array(settings, "start_hotkey", start_hotkey);
		obs_data_set_array(settings, "stop_hotkey", stop_hotkey);
		obs_data_array_release(start_hotkey);
		obs_data_array_release(stop_hotkey);
	}
	if (PauseHotkey != OBS_INVALID_HOTKEY_PAIR_ID) {
		obs_data_array_t *pause_hotkey = nullptr;
		obs_data_array_t *unpause_hotkey = nullptr;
		obs_hotkey_pair_save(PauseHotkey, &pause_hotkey, &unpause_hotkey);
		obs_data_set_array(settings, "pause_hotkey", pause_hotkey);
		obs_data_set_array(settings, "unpause_hotkey", unpause_hotkey);
		obs_data_array_release(pause_hotkey);
		obs_data_array_release(unpause_hotkey);
	}
	if (extraHotkey != OBS_INVALID_HOTKEY_ID) {
		obs_data_array_t *extra_hotkey = obs_hotkey_save(extraHotkey);
		obs_data_set_array(settings, "extra_hotkey", extra_hotkey);
		obs_data_array_release(extra_hotkey);
	}
	if (splitHotkey != OBS_INVALID_HOTKEY_ID) {
		obs_data_array_t *split_hotkey = obs_hotkey_save(splitHotkey);
		obs_data_set_array(settings, "split_hotkey", split_hotkey);
		obs_data_array_release(split_hotkey);
	}
	if (chapterHotkey != OBS_INVALID_HOTKEY_ID) {
		obs_data_array_t *chapter_hotkey = obs_hotkey_save(chapterHotkey);
		obs_data_set_array(settings, "chapter_hotkey", chapter_hotkey);
		obs_data_array_release(chapter_hotkey);
	}
}

void OutputWidget::UpdateSettings(obs_data_t *data)
{
	obs_data_release(settings);
	settings = data;
	obs_data_addref(settings);
	ShowOutputError({});
	outputButton->setEnabled(obs_data_get_bool(settings, "enabled") && !starting && !stopping);
	UpdateCanvas();
}

void OutputWidget::SetStarting(bool value)
{
	starting = value;
	if (starting)
		stopping = false;
	outputButton->setEnabled(obs_data_get_bool(settings, "enabled") && !starting && !stopping); // The pending label and disabled button make one accepted start visible and prevent accidental duplicate starts. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
	auto button = extraButton ? extraButton : outputButton;
	if (starting) {
		button->setText(QString::fromUtf8(obs_module_text("StartingOutput")));
		button->repaint();
	} else if (!output || !obs_output_active(output)) {
		button->setText("");
	}
}

void OutputWidget::SetStopping(bool value)
{
	stopping = value;
	if (stopping)
		starting = false;
	outputButton->setEnabled(obs_data_get_bool(settings, "enabled") && !starting && !stopping);
	auto button = extraButton ? extraButton : outputButton;
	if (stopping) {
		outputButton->setChecked(true);
		button->setText(QString::fromUtf8(obs_module_text("StoppingOutput")));
		button->repaint(); // Stop is asynchronous, so keep the live state visible and block duplicate clicks until OBS confirms the output stopped. (Codex task: 019ff120-ea11-71a3-8b65-c55b45cac2fe)
	} else if (!output || !obs_output_active(output)) {
		button->setText("");
	}
}

void OutputWidget::UpdateCanvas()
{
	QString outputStyle = "OutputWidget[streaming=\"true\"] { background: rgb(0,210,153); }";
	auto canvas_name = obs_data_get_string(settings, "canvas");
	auto video_encoders = obs_data_get_array(settings, "video_encoders");
	auto count = obs_data_array_count(video_encoders);
	QSet<QString> canvases;
	for (size_t i = 0; i < count; i++) {
		auto item = obs_data_array_item(video_encoders, i);
		if (!item)
			continue;
		auto cn = obs_data_get_string(item, "canvas");
		canvases.insert(QString::fromUtf8(cn[0] == '\0' ? obs_module_text("MainCanvas") : cn));
		obs_data_release(item);
	}
	canvasLabel->setText(canvases.isEmpty()
				     ? QString::fromUtf8(canvas_name[0] == '\0' ? obs_module_text("MainCanvas") : canvas_name)
				     : canvases.values().join(", "));
	obs_data_array_release(video_encoders);

	auto canvas = obs_data_get_array(current_profile_config, "canvas");
	count = obs_data_array_count(canvas);
	for (size_t i = 0; i < count; i++) {
		auto item = obs_data_array_item(canvas, i);
		if (!item)
			continue;
		auto cn = obs_data_get_string(item, "name");
		if (cn[0] != '\0' && strcmp(cn, canvas_name) == 0) {
			auto c = color_from_int(obs_data_get_int(item, "color"));
			outputStyle += QString("OutputWidget { border: 2px solid %1;}").arg(c.name(QColor::HexRgb));
			obs_data_release(item);
			break;
		}
		obs_data_release(item);
	}
	obs_data_array_release(canvas);
	setStyleSheet(outputStyle);
}

void OutputWidget::ensure_directory(char *path)
{
#ifdef _WIN32
	char *backslash = strrchr(path, '\\');
	if (backslash)
		*backslash = '/';
#endif

	char *slash = strrchr(path, '/');
	if (slash) {
		*slash = 0;
		os_mkdirs(path);
		*slash = '/';
	}

#ifdef _WIN32
	if (backslash)
		*backslash = '\\';
#endif
}

bool OutputWidget::AddChapter(const char *chapter_name)
{
	if (!output)
		return false;
	proc_handler_t *ph = obs_output_get_proc_handler(output);
	calldata cd;
	calldata_init(&cd);
	calldata_set_string(&cd, "chapter_name", chapter_name);
	bool result = proc_handler_call(ph, "add_chapter", &cd);
	calldata_free(&cd);
	return result;
}

bool OutputWidget::StartOutput(std::function<void()> onStarted)
{
	if (output && obs_output_active(output)) {
		onStarted();
		return true;
	}
	if (starting || stopping)
		return false;
	this->onStarted = onStarted;
	auto starting = StartOutput(true);
	if (!starting)
		this->onStarted = nullptr;
	return starting;
}

void OutputWidget::StopOutput()
{
	if (!output || !obs_output_active(output))
		return;
	SetStopping(true);

	if (obs_output_get_active_delay(output) > 0) {
		obs_output_stop(output);
	} else {
		obs_output_force_stop(output);
	}
}

bool OutputWidget::IsStream() const
{
	const auto output_type = obs_data_get_string(settings, "type");
	if (strcmp(output_type, "ffmpeg") == 0) {
		return !obs_data_get_bool(settings, "save_file");
	}
	return (output_type[0] == '\0' || strcmp(output_type, "stream") == 0);
}

bool OutputWidget::IsRecord() const
{
	const auto output_type = obs_data_get_string(settings, "type");
	if (strcmp(output_type, "ffmpeg") == 0) {
		return obs_data_get_bool(settings, "save_file");
	}
	return (strcmp(output_type, "record") == 0 || strcmp(output_type, "backtrack") == 0);
}

const char *OutputWidget::GetOutputType() const
{
	const auto output_type = obs_data_get_string(settings, "type");
	if (output_type[0] == '\0')
		return "stream";
	else
		return output_type;
}
