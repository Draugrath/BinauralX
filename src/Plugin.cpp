#include "PCH.h"
#include "Version.h"
#include "Settings.h"
#include "Camera.h"
#include "Hrtf.h"
#include "Menu.h"

#include <spdlog/sinks/basic_file_sink.h>

void InitializeLog()
{
	auto path = logger::log_directory();
	if (!path) {
		return;
	}

	*path /= std::format("{}.log", Plugin::NAME);
	auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
	auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));

	log->set_level(spdlog::level::info);
	log->flush_on(spdlog::level::info);

	spdlog::set_default_logger(std::move(log));
	spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	InitializeLog();
	SKSE::Init(a_skse);
	logger::info("Loaded v{}.{}.{} | {} {}",
		Plugin::VERSION.major(),
		Plugin::VERSION.minor(),
		Plugin::VERSION.patch(),
		REL::Module::IsVR() ? "VR" : REL::Module::IsAE() ? "AE" : "SE",
		REL::Module::get().version().string("."));

	Settings::GetSingleton().Load();
	if (Settings::GetSingleton().enabled) {
		Hrtf::Install();
	}
	if (Settings::GetSingleton().perspectiveCorrection) {
		Camera::Install();
	}
	SKSE::GetMessagingInterface()->RegisterListener([](SKSE::MessagingInterface::Message* a_message) {
		if (a_message->type == SKSE::MessagingInterface::kPostLoad && Menu::Register() && !Settings::GetSingleton().enabled) {
			Hrtf::Install();
		} else if (a_message->type == SKSE::MessagingInterface::kDataLoaded) {
			Hrtf::CheckOtherMods();
		}
	});
	return true;
}
