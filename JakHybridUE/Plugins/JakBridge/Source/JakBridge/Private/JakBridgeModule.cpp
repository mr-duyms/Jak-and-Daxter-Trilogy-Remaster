#include "JakBridgeModule.h"

DEFINE_LOG_CATEGORY(LogJakBridge);

void FJakBridgeModule::StartupModule()
{
	UE_LOG(LogJakBridge, Log, TEXT("JakBridge module started."));
}

void FJakBridgeModule::ShutdownModule()
{
	UE_LOG(LogJakBridge, Log, TEXT("JakBridge module shutdown."));
}

IMPLEMENT_MODULE(FJakBridgeModule, JakBridge)
