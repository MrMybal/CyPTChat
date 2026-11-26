#pragma once
/// Umbrella header; Core-only consumers may include individual Core headers instead.
#include <CyPTChat/Core/Engine.hpp>
#include <CyPTChat/Core/Markdown.hpp>
#include <CyPTChat/Core/Scheduler.hpp>
#include <CyPTChat/Version.hpp>
#ifdef CYPTCHAT_HAS_SYNC
#include <CyPTChat/Sync/FileSegmentSync.hpp>
#include <CyPTChat/Sync/TransportSync.hpp>
#endif
#ifdef CYPTCHAT_HAS_FRONTENDBRIDGE
#include <CyPTChat/Bridge/FrontendBridge.hpp>
#endif
#ifdef CYPTCHAT_HAS_ATTACHMENTS
#include <CyPTChat/Adapters/CyPSendProvider.hpp>
#endif
#ifdef CYPTCHAT_HAS_RTC
#include <CyPTChat/Adapters/CyRtcProvider.hpp>
#endif
