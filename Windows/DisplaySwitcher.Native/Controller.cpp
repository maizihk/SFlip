#include "pch.h"
#include "Localization.h"
#include "Controller.h"
#include "AutoStart.h"
#include "Diagnostics.h"
#include "DdcBackends.h"
#include "DiagnosticReport.h"
#include "SettingsWindow.xaml.h"
#include "SystemActions.h"
#include "TrayIcon.h"
#include "UsbWatcher.h"

using namespace winrt;

namespace
{
    int64_t NowMilliseconds()
    {
        return static_cast<int64_t>(std::llround(::DisplaySwitcher::Native::UdpPeer::TimestampNow() * 1000.0));
    }

    bool EqualId(std::wstring const& left, std::wstring const& right)
    {
        return _wcsicmp(left.c_str(), right.c_str()) == 0;
    }

    bool SamePairingCode(std::wstring const& left, std::wstring const& right)
    {
        try
        {
            return ::DisplaySwitcher::Native::NormalizeV2PairingSecret(left) ==
                ::DisplaySwitcher::Native::NormalizeV2PairingSecret(right);
        }
        catch (...) { return false; }
    }

    ::DisplaySwitcher::Native::UsbSwitchInitialState BuildUsbRuntimeState(
        ::DisplaySwitcher::Native::AppConfig const& config, bool learning, bool topologyAllowsUsb)
    {
        using namespace ::DisplaySwitcher::Native;
        auto completeProfiles = config.EnabledCompleteProfiles();
        bool collaborationValid{};
        if (config.usbSwitch.collaborationWakeEnabled)
        {
            auto profile = config.FindCollaborationProfile(config.usbSwitch.collaborationProfileId);
            collaborationValid = profile && profile->coordinationEnabled &&
                std::any_of(completeProfiles.begin(), completeProfiles.end(), [&](auto const& item)
                    { return EqualId(item.id, profile->id); });
        }
        UsbSwitchInitialState state{ config.usbSwitch.enabled, learning,
            config.displayConfigurationSafeMode || !topologyAllowsUsb, std::nullopt,
            config.usbSwitch.collaborationWakeEnabled, collaborationValid };
        for (auto const& display : config.displays)
            state.displayMappings.push_back({ display.id, config.UsbInputForDisplay(display.id),
                topologyAllowsUsb && IsDisplayDdcResolved(display), true });
        state.bindingKey = config.usbSwitch.deviceLocalReference + L"|" +
            std::to_wstring(config.usbSwitch.vendorId) + L"|" + std::to_wstring(config.usbSwitch.productId);
        return state;
    }

}

namespace DisplaySwitcher::Native
{
    std::shared_ptr<Controller> Controller::Create(Microsoft::UI::Dispatching::DispatcherQueue const& dispatcher,
        std::function<void()> exitApplication)
    {
        auto controller = std::shared_ptr<Controller>(new Controller(dispatcher, std::move(exitApplication)));
        controller->Initialize();
        return controller;
    }

    Controller::Controller(Microsoft::UI::Dispatching::DispatcherQueue const& dispatcher, std::function<void()> exitApplication) :
        dispatcher_(dispatcher), exitApplication_(std::move(exitApplication)), config_(AppConfig::Load(&firstRun_))
    {
    }

    void Controller::Initialize()
    {
        auto started = std::chrono::steady_clock::now();
        sideEffectGate_.Block();
        SetDetailedDiagnosticRecordingEnabled(Config().detailedDiagnosticRecording);
        ResetDiagnosticLog();
        std::weak_ptr<Controller> weak = shared_from_this();
        usbWatcher_ = std::make_unique<UsbWatcher>(-1, -1, [weak](uint64_t generation, bool present)
        {
            if (auto self = weak.lock()) self->Enqueue([weak, generation, present]
                { if (auto value = weak.lock()) value->OnUsbPresenceChanged(generation, present); });
        });
        peer_ = std::make_unique<UdpPeer>([weak](UdpPeer::Datagram const& datagram)
        {
            if (auto self = weak.lock()) self->Enqueue([weak, datagram] { if (auto value = weak.lock()) value->HandleDatagram(datagram); });
        }, [weak](std::wstring const& error)
        {
            if (auto self = weak.lock())
            {
                self->SetStatus(UiMessage::Verbatim(error));
                self->SetPeerConnectionStatus(UiMessage(L"连接错误：{error}", {{L"error", error}}), false);
            }
        });
        trayIcon_ = std::make_unique<TrayIcon>(
            [weak] { if (auto self = weak.lock()) self->ShowSettings(); },
            [weak](std::wstring const& profileId) { if (auto self = weak.lock()) self->ManualSwitch(profileId); },
            [weak](std::wstring const& displayId, DdcVcpCode code, int value)
            { if (auto self = weak.lock()) self->WriteTrayDdc(displayId, code, value); },
            [weak](MediaKeyAction action) { if (auto self = weak.lock()) self->OnMediaKey(action); },
            [weak] { if (auto self = weak.lock()) self->OnDisplayTopologyChanged(); },
            [weak] { if (auto self = weak.lock()) { auto exit = self->exitApplication_; if (exit) exit(); } });
        SetStatus(UiMessage(L"正在启动…"));
        WriteDiagnostic("startup.tray_ready duration_ms=" + std::to_string(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
        startupSettingsRequested_ = firstRun_;
        auto enumeration = std::make_shared<std::optional<DdcEnumerationResult>>();
        startupTask_.Start(
            [weak, enumeration]
            {
                auto self = weak.lock();
                if (!self || self->disposed_) return;
                auto started = std::chrono::steady_clock::now();
                enumeration->reset();
                if (!self->Config().displayConfigurationSafeMode)
                {
                    // Invalidation also stays off the UI thread: the native backend
                    // shares a lock with the potentially slow driver enumeration.
                    self->ddcBackends_.InvalidateTopology();
                    *enumeration = EnumerateDdcMonitors(self->ddcBackends_.Lookup(NativeDdcBackendKey));
                }
                WriteDiagnostic("startup.display_enumeration duration_ms=" + std::to_string(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
            },
            [](std::function<void()> work) { std::thread(std::move(work)).detach(); },
            [weak](std::function<void()> completion)
            { if (auto self = weak.lock(); self && !self->disposed_) self->Enqueue(std::move(completion)); },
            [weak, enumeration](bool success)
            {
                auto self = weak.lock();
                if (!self || self->disposed_) return;
                if (!success)
                {
                    std::scoped_lock lock(self->configMutex_);
                    self->config_.EnterSafeState();
                }
                auto started = std::chrono::steady_clock::now();
                self->ApplyConfiguration(true, false, enumeration->has_value() ? &enumeration->value() : nullptr);
                WriteDiagnostic("startup.configuration_ready duration_ms=" + std::to_string(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
                if (self->startupSettingsRequested_)
                    self->ShowSettings(enumeration->has_value() ? &enumeration->value() : nullptr);
            });
    }

    Controller::~Controller() { Dispose(); }

    AppConfig Controller::Config() const
    {
        std::scoped_lock lock(configMutex_);
        return config_;
    }

    void Controller::ApplyConfiguration(bool applyAutoStart, bool preserveProbeReplay,
        DdcEnumerationResult const* initialEnumeration)
    {
        manualSwitch_.RevokeWrites();
        ++configurationGeneration_;
        ++sideEffectGeneration_;
        sideEffectGate_.Block();
        manualSwitch_.Reset();
        v2KeyCache_.Clear();
        trayDdcWrites_.CancelPending();
        {
            std::scoped_lock lock(mediaKeyMutex_);
            mediaKeyEvents_.clear();
            mediaKeyRouter_.ResetPending(configurationGeneration_.load());
        }
        auto config = Config();
        auto currentTopologyTrust = DisplayTopologyTrust::IncompleteOrUnavailable;
        bool currentTopologyAuthoritative{};
        SetDetailedDiagnosticRecordingEnabled(config.detailedDiagnosticRecording);
        if (!config.displayConfigurationSafeMode)
        {
            try
            {
                auto enumeration = initialEnumeration ? *initialEnumeration :
                    EnumerateDdcMonitors(ddcBackends_.Lookup(NativeDdcBackendKey));
                currentTopologyTrust = enumeration.topologyTrust;
                currentTopologyAuthoritative = enumeration.IsTrustedNonEmptySnapshot();
                if (enumeration.IsTrustedNonEmptySnapshot())
                {
                    auto reconciled = ReconcileDisplayConfigurations(
                        config.displays, enumeration.monitors, enumeration.topologyTrust);
                    config.displays = std::move(reconciled.displays);
                    if (reconciled.changed) config.Save();
                    std::scoped_lock lock(configMutex_);
                    config_ = config;
                }
            }
            catch (...)
            {
                config.EnterSafeState();
                std::scoped_lock lock(configMutex_);
                config_ = config;
            }
        }
        std::vector<std::pair<std::wstring, std::wstring>> menuProfiles;
        for (auto const& profile : config.EnabledCompleteProfiles()) menuProfiles.emplace_back(profile.id, profile.name);
        trayIcon_->SetProfiles(std::move(menuProfiles));
        RefreshTrayDdcControls();
        StopPeerHealthCheck();
        {
            std::scoped_lock lock(peerLifecycleMutex_);
            peer_->Stop();
        }
        displayDiagnostics_->Reconcile(config.displays);
        if (config.displayConfigurationSafeMode) diagnosticHeartbeats_.Reset();
        else diagnosticHeartbeats_.Reconcile(config.localEndpointId, config.collaborationProfiles);
        auto usbConfigured = config.HasUsbDeviceConfiguration();
        auto hasUsbMapping = std::any_of(config.usbSwitch.displayInputs.begin(), config.usbSwitch.displayInputs.end(),
            [&](auto const& mapping) { return mapping.targetInput && IsValidInputSourceValue(*mapping.targetInput)
                && FindDisplayById(config.displays, mapping.displayId); });
        auto automationConfigured = usbConfigured && hasUsbMapping;
        auto completeProfiles = config.EnabledCompleteProfiles();
        auto bootstrapProfiles = config.UnboundBootstrapProfiles();
        std::vector<V2Target> v2Targets;
        for (auto const& profile : completeProfiles)
            if (profile.peerProtocolVersion == 2 && IsValidDisplayId(profile.peerEndpointId) && !EqualId(profile.peerEndpointId, config.localEndpointId) &&
                std::count_if(completeProfiles.begin(), completeProfiles.end(), [&](auto const& candidate)
                { return candidate.peerProtocolVersion == 2 && EqualId(candidate.peerEndpointId, profile.peerEndpointId); }) == 1)
                v2Targets.push_back({ profile.peerEndpointId, 2, false });
        auto hasV2 = std::any_of(v2Targets.begin(), v2Targets.end(), [](auto const& target) { return target.protocolVersion == 2; });
        auto hasUnboundV2 = !bootstrapProfiles.empty();
        v2StateMachine_ = std::make_unique<V2StateMachine>(V2StateInitial{
            config.localEndpointId, hasV2, V2CoordinatorState::Idle, {}, {}, std::move(v2Targets) });
        auto topologyAllowsUsb = currentTopologyAuthoritative &&
            currentTopologyTrust == DisplayTopologyTrust::LocalPhysicalAuthoritative;
        trayIcon_->SetUsbSwitchActive(ProjectUsbTrayConfiguredEnabled(config.usbSwitch.enabled,
            { automationConfigured, config.displayConfigurationSafeMode,
                usbLearningActive_.load(), topologyAllowsUsb }));
        auto usbInitial = BuildUsbRuntimeState(config, usbLearningActive_.load(), topologyAllowsUsb);
        if (usbSwitchCoordinator_) usbSwitchCoordinator_->UpdateConfiguration(std::move(usbInitial));
        else usbSwitchCoordinator_ = std::make_unique<UsbSwitchCoordinator>(std::move(usbInitial));
        auto watcherGeneration = usbObservationGeneration_.BeginConfiguration();
        usbWatcher_->Reconfigure(config.usbSwitch.enabled && automationConfigured ? config.usbSwitch.vendorId : -1,
            config.usbSwitch.enabled && automationConfigured ? config.usbSwitch.productId : -1,
            config.usbSwitch.enabled && automationConfigured ? config.usbSwitch.deviceLocalReference : L"",
            watcherGeneration);
        if (!preserveProbeReplay) v2ReplayCache_.Clear();
        { std::scoped_lock lock(v2OutgoingMutex_); v2OutgoingMessages_.clear(); }
        v2PeerLastSeenMs_.clear();
        v2HealthProbes_.clear();
        if (!config.displayConfigurationSafeMode) sideEffectGate_.Allow();
        auto listenerPort = config.V2ListenerPort();
        if (!listenerPort) SetPeerConnectionStatus(!config.ReadonlyEnabledProfiles().empty() ? UiMessage(L"协同配置不完整") : UiMessage(L"协同未启用"), false);
        if (hasUnboundV2 && !hasV2)
            SetPeerConnectionStatus(std::any_of(bootstrapProfiles.begin(), bootstrapProfiles.end(),
                [](auto const& profile) { return profile.coordinationEnabled; })
                ? UiMessage(L"已开启，正在等待对端并自动连接") : UiMessage(L"协同未启用"), false);
        // Every complete profile may answer authenticated status probes. Enabled
        // profiles also probe proactively even before a peer route is cached.
        if (listenerPort && EnsurePeerListening(*listenerPort))
        {
            if (!config.EnabledStatusProbeProfiles().empty()) StartPeerHealthCheck();
        }
        if (applyAutoStart)
        {
            try { ApplyAutoStart(config.startWithWindows); }
            catch (hresult_error const& error) { ShowError(::DisplaySwitcher::Native::UiText(L"登录启动设置失败"), error.message().c_str()); }
        }
        if (config.usbSwitch.enabled && !usbConfigured) SetStatus(UiMessage(L"USB 自动切换未配置"));
        else if (config.usbSwitch.enabled && !hasUsbMapping) SetStatus(UiMessage(L"USB 显示器输入映射未配置"));
        else if (!config.usbSwitch.enabled) SetStatus(UiMessage(L"USB 自动切换未开启"));
        else
        {
            SetStatus(UiMessage(L"USB 自动切换已开启"));
        }
    }

    void Controller::EnterSafeStateAfterSaveFailure()
    {
        // Close the gate before stopping components so already queued callbacks and
        // detached hardware work cannot race the transition into the safe state.
        manualSwitch_.RevokeWrites();
        ++sideEffectGeneration_;
        sideEffectGate_.Block();
        auto safe = Config();
        safe.EnterSafeState();
        {
            std::scoped_lock lock(configMutex_);
            config_ = std::move(safe);
        }
        ApplyConfiguration(false);
    }

    void Controller::BeginUsbLearning()
    {
        if (usbLearningActive_.exchange(true)) return;
        manualSwitch_.RevokeWrites();
        ++sideEffectGeneration_;
        sideEffectGate_.Block();
        StopPeerHealthCheck();
        {
            std::scoped_lock lock(peerLifecycleMutex_);
            peer_->Stop();
        }
        usbWatcher_->Reconfigure(-1, -1, L"", usbObservationGeneration_.BeginConfiguration());
        SetPeerConnectionStatus(UiMessage(L"USB 学习中，协同已暂停"), false);
        SetStatus(UiMessage(L"正在学习 USB 设备；自动协同和硬件操作已暂停"));
    }

    void Controller::EndUsbLearning()
    {
        if (!usbLearningActive_.exchange(false)) return;
        if (usbSwitchCoordinator_) usbSwitchCoordinator_->ConfigurationChanged();
        ApplyConfiguration(false);
    }

    bool Controller::AllowsSideEffects(uint64_t generation) const noexcept
    {
        return sideEffectGate_.AllowsSideEffects() && sideEffectGeneration_.load() == generation;
    }

    InputSourceActionPlan Controller::PrepareInputSourceAction(AppConfig const& config)
    {
        auto enumeration = EnumerateDdcMonitors(ddcBackends_.Lookup(NativeDdcBackendKey));
        return PrepareInputSourceActionPlan(config, enumeration);
    }

    void Controller::OnUsbPresenceChanged(uint64_t watcherGeneration, bool present)
    {
        if (!usbObservationGeneration_.Accepts(watcherGeneration)) return;
        if (!sideEffectGate_.AllowsSideEffects() || profileDetectionActive_) return;
        auto generation = sideEffectGeneration_.load();
        auto config = Config();
        if (!AllowsSideEffects(generation)) return;
        auto hasUsbMapping = std::any_of(config.usbSwitch.displayInputs.begin(), config.usbSwitch.displayInputs.end(),
            [&](auto const& mapping) { return mapping.targetInput && IsValidInputSourceValue(*mapping.targetInput)
                && FindDisplayById(config.displays, mapping.displayId); });
        if (!config.usbSwitch.enabled || !config.HasUsbDeviceConfiguration() || !hasUsbMapping) return;
        auto plan = PrepareInputSourceAction(config);
        if (usbSwitchCoordinator_ && AllowsSideEffects(generation))
        {
            usbSwitchCoordinator_->UpdateConfiguration(BuildUsbRuntimeState(
                plan.config, usbLearningActive_.load(), plan.topologyTrusted));
            ApplyUsbActions(usbSwitchCoordinator_->ObserveUsb(NowMilliseconds(), present), plan.config, generation);
        }
        WriteDiagnostic(present ? "controller.usb_presence present=1" : "controller.usb_presence present=0");
    }

    void Controller::WakeDisplayCoalesced(std::vector<UsbSwitchAction> const& actions, uint64_t generation)
    {
        if (std::none_of(actions.begin(), actions.end(), [](auto const& action) { return action.kind == UsbSwitchAction::Kind::WakeDisplay; })) return;
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak, generation]
        {
            auto self = weak.lock();
            if (!self || self->disposed_ || !self->AllowsSideEffects(generation)) return;
            static_cast<void>(WakeDisplay());
        }).detach();
    }

    void Controller::ApplyUsbActions(std::vector<UsbSwitchAction> actions, AppConfig const& actionConfigBase,
        uint64_t generation)
    {
        if (!AllowsSideEffects(generation)) return;
        WakeDisplayCoalesced(actions, generation);
        auto config = actionConfigBase;
        std::vector<DisplayConfig> selected;
        for (auto const& action : actions)
        {
            if (action.kind != UsbSwitchAction::Kind::SwitchDisplay || !action.targetInput
                || !IsValidInputSourceValue(*action.targetInput)) continue;
            auto index = FindDisplayById(config.displays, action.displayId);
            if (!index) continue;
            auto display = config.displays[*index]; display.macInput = *action.targetInput; selected.push_back(std::move(display));
        }
        if (!selected.empty())
        {
            auto actionConfig = config; actionConfig.displays = std::move(selected);
            std::weak_ptr<Controller> weak = shared_from_this();
            std::thread([weak, generation, actionConfig]
            {
                auto self = weak.lock();
                if (!self || self->disposed_ || !self->AllowsSideEffects(generation)) return;
                auto tracker = self->displayDiagnostics_;
                tracker->Reconcile(actionConfig.displays);
                DdcCancellationSource cancellation;
                InputSourceSwitchService service(self->ddcBackends_.InputSource(),
                    [weak, generation]
                    { if (auto current = weak.lock()) return current->AllowsSideEffects(generation); return false; });
                auto result = service.SwitchDisplaysToMac(actionConfig, cancellation.Begin(),
                    [tracker](DisplayConfig const& display, bool success, DdcErrorKind error)
                    {
                        tracker->Record(display.id, display.nativeMonitorId, display.topologyGeneration,
                            DiagnosticOperationKind::InputSource,
                            error == DdcErrorKind::AmbiguousMonitor ? DiagnosticOperationState::Ambiguous :
                            (success ? DiagnosticOperationState::Success : DiagnosticOperationState::Failed));
                    });
                if (auto current = weak.lock(); current && current->AllowsSideEffects(generation))
                    current->Enqueue([weak, generation, result]
                    {
                        if (auto value = weak.lock(); value && value->AllowsSideEffects(generation))
                            value->SetStatus(result.success ? UiMessage(L"USB 已离开，显示器已切换") : UiMessage(L"USB 显示器切换部分失败：{error}", {{L"error", result.error}}));
                    });
            }).detach();
        }
        if (std::any_of(actions.begin(), actions.end(), [](auto const& action) { return action.kind == UsbSwitchAction::Kind::SendWakeDisplay; }))
            SendUsbWakeDisplay();
    }

    void Controller::SendUsbWakeDisplay()
    {
        auto config = Config();
        if (!config.usbSwitch.collaborationWakeEnabled) return;
        auto profile = config.FindCollaborationProfile(config.usbSwitch.collaborationProfileId);
        if (!profile || !profile->coordinationEnabled || profile->peerProtocolVersion != 2 || !IsValidDisplayId(profile->peerEndpointId)) return;
        SendV2({ V2Action::Kind::SendMessage, L"wake_display", NewEventId(), profile->peerEndpointId });
    }

    void Controller::ApplyV2Actions(std::vector<V2Action> actions)
    {
        auto connectedText = [this](std::wstring const& endpointId)
        {
            auto config = Config();
            auto profile = std::find_if(config.collaborationProfiles.begin(), config.collaborationProfiles.end(),
                [&](auto const& candidate)
                {
                    return candidate.coordinationEnabled && candidate.peerProtocolVersion == 2 &&
                        !EqualId(candidate.peerEndpointId, config.localEndpointId) &&
                        EqualId(candidate.peerEndpointId, endpointId);
                });
            return profile != config.collaborationProfiles.end() && !profile->name.empty()
                ? UiMessage(L"已和对端（{name}）建立连接", {{L"name", profile->name}}) : UiMessage(L"已和对端建立连接");
        };
        if (!sideEffectGate_.AllowsSideEffects() || !v2StateMachine_) return;
        for (auto const& action : actions)
        {
            switch (action.kind)
            {
            case V2Action::Kind::SendMessage: SendV2(action); break;
            case V2Action::Kind::RequestWake:
            {
                if (profileDetectionActive_) break;
                auto eventId = action.eventId;
                auto generation = sideEffectGeneration_.load();
                auto cancellation = manualSwitch_.Token();
                std::weak_ptr<Controller> weak = shared_from_this();
                std::thread([weak, eventId, generation, cancellation]
                {
                    auto self = weak.lock();
                    if (!self || self->disposed_ || !self->AllowsSideEffects(generation) || cancellation.IsCanceled()) return;
                    auto success = WakeDisplay();
                    if (auto current = weak.lock(); current && !current->disposed_)
                        current->Enqueue([weak, eventId, success, generation, cancellation]
                        {
                            if (auto value = weak.lock(); value && value->v2StateMachine_ && value->AllowsSideEffects(generation))
                                value->ApplyV2Actions(value->manualSwitch_.CompleteWake(*value->v2StateMachine_,
                                    cancellation, NowMilliseconds(), eventId, success));
                        });
                }).detach();
                break;
            }
            case V2Action::Kind::RequestSwitch:
            {
                if (profileDetectionActive_)
                {
                    ApplyV2Actions(v2StateMachine_->OnSwitchCompleted(NowMilliseconds(), action.eventId, false));
                    break;
                }
                auto decision = manualSwitch_.Binding().DecideRequestSwitch(
                    Config(), action.eventId, action.endpointId);
                if (decision.switchSelectedProfile) SwitchToProfile(decision.profileId, action.eventId);
                else ApplyV2Actions(v2StateMachine_->OnSwitchCompleted(NowMilliseconds(), action.eventId, false));
                break;
            }
            case V2Action::Kind::SetPeerReachable:
                v2StateMachine_->SetTargetReachable(action.endpointId, action.value);
                SetPeerConnectionStatus(action.value ? connectedText(action.endpointId) : UiMessage(L"连接已中断"), action.value);
                break;
            case V2Action::Kind::PromptManualSelection:
                SetStatus(UiMessage(L"对端不可用，请检查协同配置"));
                break;
            case V2Action::Kind::IgnoreMessage:
                WriteDiagnostic("protocol.v2 message_ignored=1");
                break;
            case V2Action::Kind::LockTarget:
            case V2Action::Kind::ClearEvent:
                break;
            }
        }
        // Terminal sends above must still be able to use the old binding.
        manualSwitch_.RetireUnless(v2StateMachine_->Snapshot().activeEventId);
    }

    void Controller::AdvanceStateMachine()
    {
        if (sideEffectGate_.AllowsSideEffects() && v2StateMachine_)
        {
            auto now = NowMilliseconds();
            for (auto item = v2PeerLastSeenMs_.begin(); item != v2PeerLastSeenMs_.end();)
            {
                if (now - item->second > 6000)
                {
                    v2StateMachine_->SetTargetReachable(item->first, false);
                    item = v2PeerLastSeenMs_.erase(item);
                    SetPeerConnectionStatus(UiMessage(L"连接已中断"), false);
                }
                else ++item;
            }
            for (auto item = v2HealthProbes_.begin(); item != v2HealthProbes_.end();)
                if (item->second.Expired(now)) item = v2HealthProbes_.erase(item); else ++item;
            ApplyV2Actions(v2StateMachine_->Advance(NowMilliseconds()));
        }
    }

    void Controller::StartPeerHealthCheck()
    {
        StopPeerHealthCheck();
        if (!sideEffectGate_.AllowsSideEffects()) return;
        auto config = Config();
        if (!config.EnabledStatusProbeProfiles().empty()) SetPeerConnectionStatus(UiMessage(L"正在连接对端…"), false);
        std::weak_ptr<Controller> weak = shared_from_this();
        peerHealthThread_ = std::jthread([weak](std::stop_token token)
        {
            int elapsedSinceProbe = 2000;
            while (!token.stop_requested())
            {
                auto self = weak.lock();
                if (!self || self->disposed_) return;
                self->Enqueue([weak] { if (auto value = weak.lock()) value->AdvanceStateMachine(); });
                if (elapsedSinceProbe >= 2000 && !self->Config().EnabledStatusProbeProfiles().empty())
                {
                    self->Enqueue([weak]
                    {
                        if (auto value = weak.lock())
                        {
                            auto config = value->Config();
                            for (auto const& profile : config.EnabledStatusProbeProfiles())
                                value->SendV2Probe(profile);
                        }
                    });
                    elapsedSinceProbe = 0;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
                elapsedSinceProbe += 25;
            }
        });
    }

    void Controller::StopPeerHealthCheck()
    {
        peerHealthThread_.request_stop();
        if (peerHealthThread_.joinable()) peerHealthThread_.join();
    }

    bool Controller::EnsurePeerListening(int port)
    {
        if (disposed_ || !peer_ || port < 1 || port > 65535 || !sideEffectGate_.AllowsSideEffects()) return false;
        std::scoped_lock lock(peerLifecycleMutex_);
        if (peer_->IsRunning() && peer_->LocalPort() == port) return true;
        peer_->Start(port);
        return peer_->IsRunning() && peer_->LocalPort() == port;
    }

    bool Controller::IsPeerListening(int port) const
    {
        if (!peer_ || port < 1 || port > 65535) return false;
        std::scoped_lock lock(peerLifecycleMutex_);
        return peer_->IsRunning() && peer_->LocalPort() == port;
    }

    void Controller::HandleDatagram(UdpPeer::Datagram const& datagram)
    {
        if (!sideEffectGate_.AllowsSideEffects()) return;
        if (!IsV2Datagram(datagram.data)) return;
        V2Message message; auto parsed = ParseV2Message(datagram.data, message); if (!parsed.accepted) return;
        if (message.type == L"status_probe") WriteDiagnostic("protocol.v2.status_probe_received");
        auto config = Config();
        auto configurationGeneration = configurationGeneration_.load();
        if (profileDetection_ && profileDetection_->session.WaitingForV2() && message.type == L"status_response" &&
            EqualId(message.eventId, profileDetection_->session.PendingEventId()))
        {
            if (!UdpPeer::SourceMatches(datagram.source, profileDetection_->profile.peerHost,
                profileDetection_->profile.peerPort)) return;
            auto detectionProfiles = profileDetection_->workingConfig.UnboundBootstrapProfiles();
            auto detectionMatches = std::count_if(
                detectionProfiles.begin(), detectionProfiles.end(),
                [&](auto const& candidate)
                {
                    return SamePairingCode(candidate.pairingCode, profileDetection_->profile.pairingCode) &&
                        UdpPeer::SourceMatches(datagram.source, candidate.peerHost, candidate.peerPort);
                });
            if (detectionMatches != 1) return;
            WriteDiagnostic("profile_detection.response_received");
            auto detectionGeneration = profileDetection_->generation;
            auto localEndpointId = profileDetection_->workingConfig.localEndpointId;
            auto pairingCode = profileDetection_->profile.pairingCode;
            std::weak_ptr<Controller> weak = shared_from_this();
            std::thread([weak, message = std::move(message), detectionGeneration,
                localEndpointId = std::move(localEndpointId), pairingCode = std::move(pairingCode)]
            {
                auto self = weak.lock();
                if (!self || self->disposed_ || self->profileDetectionGeneration_ != detectionGeneration) return;
                V2ValidationResult validation;
                try
                {
                    auto key = self->v2KeyCache_.Get(pairingCode, message.sourceEndpointId);
                    validation = ValidateV2Message(message, localEndpointId, message.sourceEndpointId, key,
                        static_cast<int64_t>(UdpPeer::TimestampNow()), &self->profileDetectionReplayCache_, NowMilliseconds());
                }
                catch (...) { return; }
                if (!validation.accepted && validation.reason != L"authentication_failed") return;
                WriteDiagnostic(validation.accepted ? "profile_detection.response_authenticated" :
                    "profile_detection.response_authentication_failed");
                self->Enqueue([weak, message = std::move(message), detectionGeneration,
                    authenticated = validation.accepted]
                {
                    if (auto value = weak.lock(); value && !value->disposed_ && value->profileDetection_ &&
                        value->profileDetection_->generation == detectionGeneration &&
                        value->profileDetection_->session.WaitingForV2() &&
                        EqualId(value->profileDetection_->session.PendingEventId(), message.eventId))
                        value->ApplyProfileDetectionAction(value->profileDetection_->session.OnV2StatusResponse(
                            NowMilliseconds(), message.eventId, message.sourceEndpointId, authenticated));
                });
            }).detach();
            return;
        }
        if (message.type == L"status_response")
        {
            auto now = NowMilliseconds();
            std::vector<CollaborationProfile> responseCandidates;
            for (auto const& profile : config.EnabledStatusProbeProfiles())
            {
                auto pending = v2HealthProbes_.find(profile.id);
                if (pending != v2HealthProbes_.end() && pending->second.Matches(message.eventId, now) &&
                    UdpPeer::SourceMatches(datagram.source, profile.peerHost, profile.peerPort))
                    responseCandidates.push_back(profile);
            }
            if (responseCandidates.size() != 1) return;
            auto profile = responseCandidates.front();
            auto statusProfiles = config.UnboundBootstrapProfiles();
            auto matchingCredentials = std::count_if(
                statusProfiles.begin(), statusProfiles.end(),
                [&](auto const& candidate)
                {
                    return SamePairingCode(candidate.pairingCode, profile.pairingCode) &&
                        UdpPeer::SourceMatches(datagram.source, candidate.peerHost, candidate.peerPort);
                });
            if (matchingCredentials != 1) return;
            auto localEndpointId = config.localEndpointId;
            std::weak_ptr<Controller> weak = shared_from_this();
            std::thread([weak, message = std::move(message), profile = std::move(profile),
                localEndpointId = std::move(localEndpointId), configurationGeneration]
            {
                auto self = weak.lock();
                if (!self || self->disposed_ ||
                    self->configurationGeneration_.load() != configurationGeneration) return;
                V2ValidationResult validation;
                try
                {
                    validation = ValidateV2Message(message, localEndpointId, message.sourceEndpointId,
                        self->v2KeyCache_.Get(profile.pairingCode, message.sourceEndpointId),
                        static_cast<int64_t>(UdpPeer::TimestampNow()), &self->v2ReplayCache_, NowMilliseconds());
                }
                catch (...) { return; }
                if (!validation.accepted) return;
                self->Enqueue([weak, message = std::move(message), profileId = profile.id,
                    configurationGeneration]
                {
                    auto current = weak.lock();
                    if (!current || current->disposed_ ||
                        current->configurationGeneration_.load() != configurationGeneration) return;
                    auto pending = current->v2HealthProbes_.find(profileId);
                    auto now = NowMilliseconds();
                    if (pending == current->v2HealthProbes_.end() ||
                        !pending->second.MatchesAndConsume(message.eventId, now)) return;
                    current->v2HealthProbes_.erase(pending);
                    if (!current->ApplyAuthenticatedPeerRoute(
                        profileId, message.sourceEndpointId, configurationGeneration)) return;
                    auto applied = current->Config();
                    auto appliedProfile = applied.FindCollaborationProfile(profileId);
                    if (!appliedProfile || !appliedProfile->coordinationEnabled ||
                        !EqualId(appliedProfile->peerEndpointId, message.sourceEndpointId)) return;
                    if (current->v2StateMachine_)
                        current->v2StateMachine_->SetTargetReachable(message.sourceEndpointId, true);
                    current->v2PeerLastSeenMs_[message.sourceEndpointId] = now;
                    current->diagnosticHeartbeats_.Observe(profileId, message.sourceEndpointId, now);
                    current->SetPeerConnectionStatus(UiMessage(L"已和对端（{name}）建立连接", {{L"name", appliedProfile->name}}), true);
                });
            }).detach();
            return;
        }
        auto normalRouteMatches = std::count_if(config.collaborationProfiles.begin(), config.collaborationProfiles.end(),
            [&](auto const& candidate)
            {
                return candidate.coordinationEnabled && candidate.peerProtocolVersion == 2 &&
                    !EqualId(candidate.peerEndpointId, config.localEndpointId) &&
                    EqualId(candidate.peerEndpointId, message.sourceEndpointId);
            });
        if (ShouldRouteUnboundStatusProbe(message, config.localEndpointId, normalRouteMatches == 1))
        {
            auto candidates = config.UnboundBootstrapProfiles();
            auto sideEffectGeneration = sideEffectGeneration_.load();
            std::weak_ptr<Controller> weak = shared_from_this();
            std::thread([weak, message = std::move(message), source = datagram.source,
                config = std::move(config), candidates = std::move(candidates), configurationGeneration,
                sideEffectGeneration]
            {
                if (auto self = weak.lock(); self && !self->disposed_)
                    self->HandleUnboundStatusProbe(message, source, config, candidates,
                        configurationGeneration, sideEffectGeneration);
            }).detach();
            return;
        }
        if (!v2StateMachine_) return;
        if (normalRouteMatches != 1) return;
        auto profile = std::find_if(config.collaborationProfiles.begin(), config.collaborationProfiles.end(), [&](auto const& candidate)
        {
            return candidate.coordinationEnabled && candidate.peerProtocolVersion == 2 && !EqualId(candidate.peerEndpointId, config.localEndpointId) && EqualId(candidate.peerEndpointId, message.sourceEndpointId);
        });
        if (profile == config.collaborationProfiles.end()) return;
        auto profileId = profile->id;
        auto pairingCode = profile->pairingCode;
        auto localEndpointId = config.localEndpointId;
        auto peerEndpointId = profile->peerEndpointId;
        if (IsManualHandoverMessage(message.type) && profileDetectionActive_) return;
        auto receivedSideEffectGeneration = sideEffectGeneration_.load();
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak, message = std::move(message), profileId = std::move(profileId),
            pairingCode = std::move(pairingCode), localEndpointId = std::move(localEndpointId),
            peerEndpointId = std::move(peerEndpointId), configurationGeneration, receivedSideEffectGeneration]
        {
            auto self = weak.lock();
            if (!self || self->disposed_ || self->configurationGeneration_.load() != configurationGeneration) return;
            V2ValidationResult validation;
            try
            {
                auto key = self->v2KeyCache_.Get(pairingCode, message.sourceEndpointId);
                validation = ValidateV2Message(message, localEndpointId, peerEndpointId, key,
                    static_cast<int64_t>(UdpPeer::TimestampNow()), &self->v2ReplayCache_, NowMilliseconds());
            }
            catch (...) { return; }
            if (!validation.accepted) return;
            self->Enqueue([weak, message = std::move(message), profileId = std::move(profileId),
                validation, configurationGeneration, receivedSideEffectGeneration]
            {
                if (auto value = weak.lock())
                    value->HandleValidatedDatagram(message, profileId, validation, configurationGeneration,
                        receivedSideEffectGeneration);
            });
        }).detach();
    }

    void Controller::HandleValidatedDatagram(V2Message const& message, std::wstring const& profileId,
        V2ValidationResult const& validated, uint64_t configurationGeneration, uint64_t receivedSideEffectGeneration)
    {
        if (disposed_ || configurationGeneration_.load() != configurationGeneration || !v2StateMachine_) return;
        auto manual = IsManualHandoverMessage(message.type);
        if (manual && !CanConsumeManualHandover(receivedSideEffectGeneration, sideEffectGeneration_.load(),
            profileDetectionActive_.load())) return;
        auto config = Config();
        auto profile = config.FindCollaborationProfile(profileId);
        if (!profile || !profile->coordinationEnabled || profile->peerProtocolVersion != 2 ||
            !EqualId(profile->peerEndpointId, message.sourceEndpointId) ||
            (manual && !config.CanCoordinateWithProfile(profileId))) return;
        auto now = NowMilliseconds(); std::vector<V2Action> actions;
        if (message.type == L"status_response")
        {
            auto pending = v2HealthProbes_.find(message.sourceEndpointId);
            if (pending == v2HealthProbes_.end() || !pending->second.MatchesAndConsume(message.eventId, now)) return;
            v2HealthProbes_.erase(pending);
            v2StateMachine_->SetTargetReachable(message.sourceEndpointId, true);
            v2PeerLastSeenMs_[message.sourceEndpointId] = now;
            diagnosticHeartbeats_.Observe(profile->id, message.sourceEndpointId, now);
            SetPeerConnectionStatus(UiMessage(L"已和对端（{name}）建立连接", {{L"name", profile->name}}), true);
            return;
        }
        if (message.type == L"wake_display")
        {
            if (!validated.duplicate && usbSwitchCoordinator_)
            {
                auto generation = sideEffectGeneration_.load();
                ApplyUsbActions(usbSwitchCoordinator_->ReceiveWakeDisplay(now), Config(), generation);
            }
            return;
        }
        if (message.type != L"status_probe")
        {
            v2StateMachine_->SetTargetReachable(message.sourceEndpointId, true);
            v2PeerLastSeenMs_[message.sourceEndpointId] = now;
            diagnosticHeartbeats_.Observe(profile->id, message.sourceEndpointId, now);
            SetPeerConnectionStatus(UiMessage(L"已和对端（{name}）建立连接", {{L"name", profile->name}}), true);
        }
        if (message.type == L"status_probe") actions = v2StateMachine_->OnStatusProbe(now, message.sourceEndpointId, message.eventId, true);
        else if (message.type == L"handover_request")
        {
            actions = v2StateMachine_->OnHandoverRequest(now, message.sourceEndpointId, message.eventId, true, message.intent.value_or(L"manual"));
            manualSwitch_.ObserveInboundHandover(actions, message.sourceEndpointId);
        }
        else if (message.type == L"target_ready") actions = v2StateMachine_->OnTargetReady(now, message.sourceEndpointId, message.eventId, true, message.wakeSucceeded.value_or(false));
        else if (message.type == L"committed") actions = v2StateMachine_->OnCommitted(now, message.sourceEndpointId, message.eventId, true, message.switchSucceeded.value_or(false));
        else if (message.type == L"cancelled") actions = v2StateMachine_->OnCancelled(now, message.sourceEndpointId, message.eventId, true, message.reason.value_or(L"cancelled"));
        ApplyV2Actions(std::move(actions));
    }

    bool Controller::HandleUnboundStatusProbe(V2Message const& message, DatagramSource const& source,
        AppConfig const& config, std::vector<CollaborationProfile> const& candidates,
        uint64_t configurationGeneration, uint64_t sideEffectGeneration)
    {
        if (disposed_ || configurationGeneration_.load() != configurationGeneration ||
            !AllowsSideEffects(sideEffectGeneration)) return false;
        auto match = MatchUnboundStatusProbe(candidates, config.localEndpointId, source, message,
            static_cast<int64_t>(UdpPeer::TimestampNow()), NowMilliseconds(),
            [](CollaborationProfile const& profile, DatagramSource const& sender)
            { return UdpPeer::SourceMatches(sender, profile.peerHost, profile.peerPort); }, &v2ReplayCache_,
            [this](std::wstring const& pairingCode, std::wstring const& endpointId)
            { return v2KeyCache_.Get(pairingCode, endpointId); });
        switch (match.status)
        {
        case UnboundProbeMatchStatus::Matched: WriteDiagnostic("protocol.v2.bootstrap_matched"); break;
        case UnboundProbeMatchStatus::NoMatch: WriteDiagnostic("protocol.v2.bootstrap_no_match"); break;
        case UnboundProbeMatchStatus::AuthenticationFailed: WriteDiagnostic("protocol.v2.bootstrap_validation_rejected"); break;
        case UnboundProbeMatchStatus::Ambiguous: WriteDiagnostic("protocol.v2.bootstrap_ambiguous"); break;
        case UnboundProbeMatchStatus::EndpointConflict: WriteDiagnostic("protocol.v2.bootstrap_endpoint_conflict"); break;
        case UnboundProbeMatchStatus::NotApplicable: WriteDiagnostic("protocol.v2.bootstrap_no_match"); break;
        }
        if (match.status != UnboundProbeMatchStatus::Matched || !match.profileIndex) return false;
        auto profile = candidates[*match.profileIndex];

        Enqueue([weak = weak_from_this(), message, source, profile,
            configurationGeneration, sideEffectGeneration]
        {
            auto current = weak.lock();
            if (!current || current->disposed_ ||
                current->configurationGeneration_.load() != configurationGeneration ||
                !current->AllowsSideEffects(sideEffectGeneration)) return;
            auto latest = current->Config();
            auto latestProfile = latest.FindCollaborationProfile(profile.id);
            if (!latestProfile || latestProfile->peerHost != profile.peerHost ||
                latestProfile->peerPort != profile.peerPort ||
                !SamePairingCode(latestProfile->pairingCode, profile.pairingCode)) return;
            if (!current->ApplyAuthenticatedPeerRoute(
                profile.id, message.sourceEndpointId, configurationGeneration)) return;

            auto active = current->Config();
            auto activeProfile = active.FindCollaborationProfile(profile.id);
            if (!activeProfile || !EqualId(activeProfile->peerEndpointId, message.sourceEndpointId)) return;
            V2Message response;
            try
            {
                auto now = static_cast<int64_t>(UdpPeer::TimestampNow());
                std::scoped_lock lock(current->v2OutgoingMutex_);
                for (auto item = current->v2OutgoingMessages_.begin();
                    item != current->v2OutgoingMessages_.end();)
                    if (now - item->second.timestamp > 30)
                        item = current->v2OutgoingMessages_.erase(item);
                    else ++item;
                response = GetOrCreateStatusResponse(current->v2OutgoingMessages_, message,
                    active.localEndpointId, now, GenerateV2Nonce(), activeProfile->pairingCode,
                    [current](std::wstring const& pairingCode, std::wstring const& endpointId)
                    { return current->v2KeyCache_.Get(pairingCode, endpointId); });
            }
            catch (...) { return; }

            auto activeConfigurationGeneration = current->configurationGeneration_.load();
            auto activeSideEffectGeneration = current->sideEffectGeneration_.load();
            std::thread([weak, response = std::move(response), source,
                activeConfigurationGeneration, activeSideEffectGeneration]
            {
                auto sender = weak.lock();
                if (!sender || sender->disposed_ ||
                    !sender->AllowsSideEffects(activeSideEffectGeneration)) return;
                auto sent = sender->peer_->SendRaw(SerializeV2Message(response),
                    source.address, source.port, false,
                    [weak, activeConfigurationGeneration, activeSideEffectGeneration]
                    {
                        auto value = weak.lock();
                        return value && !value->disposed_ &&
                            value->configurationGeneration_.load() == activeConfigurationGeneration &&
                            value->AllowsSideEffects(activeSideEffectGeneration);
                    });
                WriteDiagnostic(sent ? "protocol.v2.bootstrap_response_sent success=1" :
                    "protocol.v2.bootstrap_response_sent success=0");
            }).detach();
        });
        return true;
    }
    void Controller::SendV2(V2Action const& action)
    {
        if (disposed_ || !peer_ || !sideEffectGate_.AllowsSideEffects()) return;
        auto config = Config();
        CollaborationProfile const* profile{};
        // USB wake can run off the controller thread and has no manual binding.
        auto outgoingManual = action.type == L"handover_request" || action.type == L"committed" ||
            action.type == L"cancelled";
        if (outgoingManual && !manualSwitch_.Binding().MatchesEvent(action.eventId)) return;
        auto manualMessage = outgoingManual || action.type == L"target_ready";
        if (outgoingManual)
        {
            profile = manualSwitch_.Binding().Resolve(config, action.eventId, action.endpointId);
        }
        else
        {
            auto found = std::find_if(config.collaborationProfiles.begin(), config.collaborationProfiles.end(), [&](auto const& candidate)
            {
                return candidate.coordinationEnabled && candidate.peerProtocolVersion == 2 && EqualId(candidate.peerEndpointId, action.endpointId);
            });
            if (found != config.collaborationProfiles.end() &&
                std::count_if(config.collaborationProfiles.begin(), config.collaborationProfiles.end(), [&](auto const& candidate)
                { return candidate.coordinationEnabled && candidate.peerProtocolVersion == 2 && EqualId(candidate.peerEndpointId, action.endpointId); }) == 1)
                profile = &*found;
        }
        if (!profile || EqualId(profile->peerEndpointId, config.localEndpointId) || !IsPeerListening(config.listenPort)) return;
        std::optional<ManualSwitchSendToken> manualToken;
        if (manualMessage)
        {
            auto terminal = action.type == L"committed" || action.type == L"cancelled";
            auto token = manualSwitch_.SendGate().Authorize(action.eventId, terminal);
            if (!token) return;
            manualToken = std::move(token);
        }
        auto selectedProfile = *profile;
        auto configurationGeneration = configurationGeneration_.load();
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak, action, config = std::move(config), profile = std::move(selectedProfile),
            configurationGeneration, manualToken = std::move(manualToken)]
        {
            auto self = weak.lock();
            if (!self) return;
            if (self->disposed_ || self->configurationGeneration_.load() != configurationGeneration)
            {
                if (manualToken) self->manualSwitch_.SendGate().Finish(*manualToken);
                return;
            }
            auto now = static_cast<int64_t>(UdpPeer::TimestampNow());
            auto cacheKey = action.type + L"|" + action.eventId + L"|" + action.endpointId;
            V2Message message;
            try
            {
                std::scoped_lock lock(self->v2OutgoingMutex_);
                for (auto item = self->v2OutgoingMessages_.begin(); item != self->v2OutgoingMessages_.end();)
                    if (now - item->second.timestamp > 30) item = self->v2OutgoingMessages_.erase(item); else ++item;
                auto cached = self->v2OutgoingMessages_.find(cacheKey);
                if (cached != self->v2OutgoingMessages_.end()) message = cached->second;
                else
                {
                    message.type = action.type; message.eventId = action.eventId;
                    message.sourceEndpointId = config.localEndpointId;
                    message.targetEndpointId = profile.peerEndpointId;
                    message.sourcePlatform = L"windows"; message.timestamp = now; message.nonce = GenerateV2Nonce();
                    if (!action.intent.empty()) message.intent = action.intent;
                    if (action.wakeSucceeded) message.wakeSucceeded = action.wakeSucceeded;
                    if (action.switchSucceeded) message.switchSucceeded = action.switchSucceeded;
                    if (!action.reason.empty()) message.reason = action.reason;
                    auto key = self->v2KeyCache_.Get(profile.pairingCode, config.localEndpointId);
                    message = SignV2Message(std::move(message), key);
                    self->v2OutgoingMessages_.emplace(cacheKey, message);
                }
            }
            catch (...)
            {
                if (manualToken) self->manualSwitch_.SendGate().Finish(*manualToken);
                return;
            }
            if (self->disposed_ || self->configurationGeneration_.load() != configurationGeneration)
            {
                if (manualToken) self->manualSwitch_.SendGate().Finish(*manualToken);
                return;
            }
            auto stillValid = [weak, configurationGeneration, profile, endpointId = action.endpointId,
                requiresUniqueRoute = action.type == L"target_ready", manualToken]
            {
                auto current = weak.lock();
                if (!current || current->disposed_ ||
                    current->configurationGeneration_.load() != configurationGeneration) return false;
                auto currentConfig = current->Config();
                if (current->disposed_ ||
                    current->configurationGeneration_.load() != configurationGeneration ||
                    !currentConfig.CanContinueProfileSend(profile, endpointId) ||
                    (requiresUniqueRoute && !currentConfig.CanCoordinateWithProfile(profile.id))) return false;
                return !manualToken || current->manualSwitch_.SendGate().IsValid(*manualToken);
            };
            UdpPeer::GuardedSend guardedSend;
            if (manualToken)
            {
                guardedSend = [weak, token = *manualToken](UdpPeer::SendOperation const& operation)
                    -> std::optional<int>
                {
                    auto current = weak.lock();
                    return current ? current->manualSwitch_.SendGate().WithValidToken(token, operation) :
                        std::nullopt;
                };
            }
            UdpPeer::ErrorCallback sendError;
            if (manualToken)
            {
                sendError = [weak, action, stillValid](std::wstring const& error)
                {
                    if (auto current = weak.lock()) current->Enqueue([weak, action, stillValid, error]
                    {
                        auto value = weak.lock();
                        if (!value || !value->v2StateMachine_ ||
                            !value->v2StateMachine_->AcceptsManualSendError(action) || !stillValid()) return;
                        value->SetStatus(UiMessage::Verbatim(error));
                        value->SetPeerConnectionStatus(UiMessage(L"连接错误：{error}", {{L"error", error}}), false);
                    });
                };
            }
            self->peer_->SendRaw(SerializeV2Message(message), profile.peerHost, profile.peerPort,
                action.type != L"status_probe" && action.type != L"status_response",
                stillValid, guardedSend, sendError);
            if (manualToken) self->manualSwitch_.SendGate().Finish(*manualToken);
        }).detach();
    }

    bool Controller::ApplyAuthenticatedPeerRoute(std::wstring const& profileId,
        std::wstring const& endpointId, uint64_t expectedConfigurationGeneration)
    {
        if (disposed_ || configurationGeneration_.load() != expectedConfigurationGeneration ||
            !IsValidDisplayId(endpointId)) return false;
        auto config = Config();
        auto previousProfile = config.FindCollaborationProfile(profileId);
        if (!previousProfile) return false;
        auto replacedEndpointId = previousProfile->peerEndpointId;
        auto update = config.UpdateAuthenticatedPeerRoute(profileId, endpointId);
        if (update == PeerRouteCacheUpdate::Invalid) return false;
        if (update == PeerRouteCacheUpdate::Unchanged) return true;
        try { config.Save(); }
        catch (...)
        {
            EnterSafeStateAfterSaveFailure();
            SetPeerConnectionStatus(UiMessage(L"连接信息保存失败"), false);
            return false;
        }
        auto completeProfiles = config.EnabledCompleteProfiles();
        std::vector<V2Target> targets;
        for (auto const& profile : completeProfiles)
            if (profile.peerProtocolVersion == 2 && IsValidDisplayId(profile.peerEndpointId) &&
                !EqualId(profile.peerEndpointId, config.localEndpointId) &&
                std::count_if(completeProfiles.begin(), completeProfiles.end(), [&](auto const& candidate)
                { return candidate.peerProtocolVersion == 2 && EqualId(candidate.peerEndpointId, profile.peerEndpointId); }) == 1)
                targets.push_back({ profile.peerEndpointId, 2,
                    v2PeerLastSeenMs_.contains(profile.peerEndpointId) });
        auto coordinationEnabled = !targets.empty();
        auto retiredRoute = IsRetiredPeerRoute(replacedEndpointId, endpointId, targets);
        if (v2StateMachine_)
        {
            auto const& binding = manualSwitch_.Binding();
            if (binding.ShouldCancelBeforePublishing(config))
            {
                manualSwitch_.RevokeWrites();
                SendV2({ V2Action::Kind::SendMessage, L"cancelled", binding.EventId(),
                    binding.EndpointId(), L"configuration_changed" });
                manualSwitch_.Pause(v2StateMachine_.get(), NowMilliseconds());
            }
            // Revoke the inbound send token before publishing, including when
            // another route learns our locked endpoint and makes it ambiguous.
            v2StateMachine_->UpdatePeerRoutesAfterAuthenticatedCacheChange(
                retiredRoute ? replacedEndpointId : std::wstring{}, coordinationEnabled, std::move(targets));
            manualSwitch_.RetireUnless(v2StateMachine_->Snapshot().activeEventId);
        }
        {
            std::scoped_lock lock(configMutex_);
            config_ = config;
        }
        if (settingsWindow_)
        {
            auto projected = settingsWindow_.as<::winrt::DisplaySwitcher::Native::SettingsWindow>();
            get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->SynchronizePeerRoutes(config);
        }
        if (retiredRoute)
        {
            v2PeerLastSeenMs_.erase(replacedEndpointId);
            std::scoped_lock lock(v2OutgoingMutex_);
            for (auto item = v2OutgoingMessages_.begin(); item != v2OutgoingMessages_.end();)
                if (EqualId(item->second.sourceEndpointId, replacedEndpointId) ||
                    (item->second.targetEndpointId && EqualId(*item->second.targetEndpointId, replacedEndpointId)))
                    item = v2OutgoingMessages_.erase(item);
                else ++item;
        }
        std::vector<std::pair<std::wstring, std::wstring>> menuProfiles;
        for (auto const& profile : completeProfiles) menuProfiles.emplace_back(profile.id, profile.name);
        trayIcon_->SetProfiles(std::move(menuProfiles));
        return true;
    }
    void Controller::SendV2Probe(CollaborationProfile const& profile)
    {
        if (disposed_ || profileDetectionActive_ || !peer_ || !sideEffectGate_.AllowsSideEffects()) return;
        auto config = Config();
        auto probeProfiles = config.EnabledStatusProbeProfiles();
        if (!std::any_of(probeProfiles.begin(), probeProfiles.end(), [&](auto const& candidate)
            { return EqualId(candidate.id, profile.id); })) return;
        auto eventId = NewEventId();
        if (!v2HealthProbes_[profile.id].BeginIfNeeded(eventId, NowMilliseconds(), 10000)) return;
        StatusProbeErrorGeneration generation{ configurationGeneration_.load(), sideEffectGeneration_.load(),
            profileDetectionGeneration_.load() };
        auto probeSequence = statusProbeErrorOrder_.BeginProbe();
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak, config = std::move(config), profile, eventId = std::move(eventId), generation, probeSequence]
        {
            auto self = weak.lock();
            if (!self || self->disposed_ || !self->AllowsSideEffects(generation.sideEffects) ||
                self->configurationGeneration_.load() != generation.configuration) return;
            try
            {
                auto message = CreateStatusProbe(config.localEndpointId, eventId,
                    static_cast<int64_t>(UdpPeer::TimestampNow()), GenerateV2Nonce(), profile.pairingCode,
                    [self](std::wstring const& pairingCode, std::wstring const& endpointId)
                    { return self->v2KeyCache_.Get(pairingCode, endpointId); });
                self->peer_->SendRaw(SerializeV2Message(message), profile.peerHost, profile.peerPort, false,
                    [weak, generation]
                    {
                        auto current = weak.lock();
                        return current && !current->disposed_ &&
                            current->configurationGeneration_.load() == generation.configuration &&
                            current->AllowsSideEffects(generation.sideEffects);
                    }, {}, [weak, generation, probeSequence, profileId = profile.id, eventId](std::wstring const& error)
                    {
                        // DNS can fail before SendRaw reaches stillValid. Check UI state only at delivery.
                        if (auto current = weak.lock()) current->Enqueue([weak, generation, probeSequence, profileId, eventId, error]
                        {
                            auto value = weak.lock();
                            if (!value) return;
                            auto pending = value->v2HealthProbes_.find(profileId);
                            if (pending == value->v2HealthProbes_.end()) return;
                            StatusProbeErrorGeneration currentGeneration{ value->configurationGeneration_.load(),
                                value->sideEffectGeneration_.load(), value->profileDetectionGeneration_.load() };
                            if (!pending->second.TryConsumeSendError(eventId, NowMilliseconds(), generation,
                                currentGeneration, value->disposed_.load(), value->profileDetectionActive_.load(),
                                value->sideEffectGate_.AllowsSideEffects(), value->statusProbeErrorOrder_, probeSequence)) return;
                            value->SetStatus(UiMessage::Verbatim(error));
                            value->PublishPeerConnectionStatus(UiMessage(L"连接错误：{error}", {{L"error", error}}), false);
                        });
                    });
            }
            catch (...) {}
        }).detach();
    }

    void Controller::SwitchToProfile(std::wstring const& profileId, std::optional<std::wstring> eventId)
    {
        if (!sideEffectGate_.AllowsSideEffects() || profileDetectionActive_) return;
        auto config = Config();
        auto profile = config.FindCollaborationProfile(profileId);
        if (!config.CanCoordinateWithProfile(profileId))
        {
            SetStatus(profile && profile->coordinationEnabled
                ? UiMessage(L"正在连接对端，请稍后重试") : UiMessage(L"协同配置不可用"));
            return;
        }
        auto name = profile->name;
        auto cancellation = eventId ? manualSwitch_.Token() : DdcCancellationToken{};
        SetStatus(UiMessage(L"正在切换到 {name}…", {{L"name", name}}));
        auto generation = sideEffectGeneration_.load();
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak, config, profileId, name, generation, eventId, cancellation]
        {
            auto controller = weak.lock();
            if (!controller || controller->disposed_ || !controller->AllowsSideEffects(generation) || cancellation.IsCanceled()) return;
            auto tracker = controller->displayDiagnostics_;
            auto plan = controller->PrepareInputSourceAction(config);
            if (cancellation.IsCanceled()) return;
            size_t missing{};
            ActionResult result;
            if (!plan.topologyTrusted) result = { false, plan.error };
            else
            {
                auto selection = plan.config.SelectProfileDisplays(profileId);
                missing = selection.missingDisplayIds.size();
                if (selection.mappedDisplays.empty())
                    result = { false, ::DisplaySwitcher::Native::UiText(L"该配置没有可用的显示器映射") };
                else
                {
                    auto actionConfig = plan.config;
                    actionConfig.displays = std::move(selection.mappedDisplays);
                    tracker->Reconcile(actionConfig.displays, cancellation);
                    InputSourceSwitchService service(controller->ddcBackends_.InputSource(),
                        [weak, generation]
                        { if (auto current = weak.lock()) return current->AllowsSideEffects(generation); return false; });
                    result = service.SwitchDisplaysToMac(actionConfig, cancellation,
                        [tracker, cancellation](DisplayConfig const& display, bool success, DdcErrorKind error)
                        {
                            tracker->Record(display.id, display.nativeMonitorId, display.topologyGeneration,
                                DiagnosticOperationKind::InputSource,
                                error == DdcErrorKind::AmbiguousMonitor ? DiagnosticOperationState::Ambiguous :
                                (success ? DiagnosticOperationState::Success : DiagnosticOperationState::Failed), cancellation);
                        });
                }
            }
            if (auto self = weak.lock(); self && !self->disposed_)
                self->Enqueue([weak, result, name, missing, generation, eventId, cancellation]
                {
                    if (auto value = weak.lock(); value && !value->disposed_ &&
                        value->AllowsSideEffects(generation) && !cancellation.IsCanceled())
                    {
                        if (eventId)
                        {
                            if (!value->v2StateMachine_) return;
                            auto actions = value->manualSwitch_.CompleteSwitch(*value->v2StateMachine_,
                                cancellation, NowMilliseconds(), *eventId, result.success);
                            if (actions.empty()) return;
                            value->ApplyV2Actions(std::move(actions));
                        }
                        auto text = TraySwitchOutcomeMessage(name, result.error, result.success, missing);
                        value->SetStatus(text);
                        if (!result.success) value->ShowError(::DisplaySwitcher::Native::UiText(L"显示器切换失败"), result.error.empty() ? ::DisplaySwitcher::Native::UiText(L"未知错误") : result.error);
                    }
                });
        }).detach();
    }

    void Controller::ManualSwitch(std::wstring const& profileId)
    {
        if (profileDetectionActive_) { SetStatus(UiMessage(L"正在检测协同配置，请稍候")); return; }
        auto config = Config(); auto profile = config.FindCollaborationProfile(profileId);
        if (profile && profile->coordinationEnabled && profile->peerProtocolVersion == 2 && IsValidDisplayId(profile->peerEndpointId) && v2StateMachine_)
        {
            auto eventId = NewEventId();
            if (!manualSwitch_.Begin(config, profileId, eventId))
            {
                SetStatus(UiMessage(L"协同 endpoint 配置有冲突，未执行切换"));
                return;
            }
            ApplyV2Actions(v2StateMachine_->OnManualSelect(NowMilliseconds(), profile->peerEndpointId, eventId));
            return;
        }
        SwitchToProfile(profileId);
    }

    void Controller::WriteTrayDdc(std::wstring const& displayId, DdcVcpCode code, int value)
    {
        if (!sideEffectGate_.AllowsSideEffects() || profileDetectionActive_) return;
        auto generation = sideEffectGeneration_.load();
        std::scoped_lock lock(mediaKeyMutex_);
        if (!AllowsSideEffects(generation)) return;
        auto config = Config();
        auto backend = ddcBackends_.Lookup(NativeDdcBackendKey);
        auto trust = backend ? backend->TopologyTrust() : DisplayTopologyTrust::IncompleteOrUnavailable;
        for (auto const& control : BuildDdcControlProjection(config, trust, true))
        {
            if (control.code != code || !EqualId(control.displayId, displayId)
                || control.targetDisplayIds.empty()) continue;
            mediaKeyRouter_.OnWriteSubmitted(control.targetDisplayIds, code, value);
            DdcWriteRequest request{ displayId, code, value, generation };
            request.projectedTargetDisplayIds = control.targetDisplayIds;
            SubmitDdcWrite(std::move(request));
            break;
        }
    }

    void Controller::SubmitDdcWrite(DdcWriteRequest request)
    {
        if (!AllowsSideEffects(request.generation) || profileDetectionActive_) return;
        if (!trayDdcWrites_.Submit(std::move(request))) return;
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak] { if (auto self = weak.lock()) self->ProcessTrayDdcWrites(); }).detach();
    }

    void Controller::OnMediaKey(MediaKeyAction action)
    {
        if (!sideEffectGate_.AllowsSideEffects() || profileDetectionActive_ || disposed_) return;
        auto generation = sideEffectGeneration_.load();
        bool startWorker{};
        {
            std::scoped_lock lock(mediaKeyMutex_);
            mediaKeyEvents_.push_back({ action, generation });
            if (!mediaKeyWorkerActive_)
            {
                mediaKeyWorkerActive_ = true;
                startWorker = true;
            }
        }
        if (!startWorker) return;
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak] { if (auto self = weak.lock()) self->ProcessMediaKeyEvents(); }).detach();
    }

    void Controller::ProcessMediaKeyEvents()
    {
        for (;;)
        {
            std::vector<std::pair<MediaKeyAction, uint64_t>> events;
            {
                std::scoped_lock lock(mediaKeyMutex_);
                if (mediaKeyEvents_.empty())
                {
                    mediaKeyWorkerActive_ = false;
                    return;
                }
                events.swap(mediaKeyEvents_);
            }
            auto generation = events.front().second;
            if (!AllowsSideEffects(generation) || profileDetectionActive_) continue;
            auto baseConfig = Config();
            auto actionPlan = PrepareInputSourceAction(baseConfig);
            if (!AllowsSideEffects(generation) || !actionPlan.topologyTrusted) continue;
            auto backend = ddcBackends_.Lookup(NativeDdcBackendKey);
            auto trust = backend ? backend->TopologyTrust() : DisplayTopologyTrust::IncompleteOrUnavailable;
            for (auto const& event : events)
            {
                if (event.second != generation || !AllowsSideEffects(generation)) continue;
                MediaKeyPlan mediaPlan;
                std::shared_ptr<AppConfig const> actionConfig;
                {
                    std::scoped_lock lock(mediaKeyMutex_);
                    if (!AllowsSideEffects(generation)) continue;
                    // Topology belongs to this action; values must include the latest
                    // completed write before the router releases its pending projection.
                    auto latest = Config();
                    auto currentAction = actionPlan.config;
                    for (auto& display : currentAction.displays)
                    {
                        auto index = FindDisplayById(latest.displays, display.id);
                        if (!index) continue;
                        auto const& saved = latest.displays[*index];
                        display.brightnessValue = saved.brightnessValue;
                        display.brightnessMax = saved.brightnessMax;
                        display.volumeValue = saved.volumeValue;
                        display.volumeMax = saved.volumeMax;
                    }
                    actionConfig = std::make_shared<AppConfig const>(std::move(currentAction));
                    mediaPlan = mediaKeyRouter_.Plan(*actionConfig, trust, event.first,
                        configurationGeneration_.load(), 5);
                    // Keep projection and queue ordering identical across slider and media input.
                    for (auto const& write : mediaPlan.writes)
                    {
                        DdcWriteRequest request{ write.displayId, write.code, write.value, generation };
                        request.actionConfig = actionConfig;
                        request.linkAllDisplays = write.linked;
                        request.projectedTargetDisplayIds = write.targetDisplayIds;
                        SubmitDdcWrite(std::move(request));
                    }
                }
                WriteDiagnostic("media_key.plan state=" + std::to_string(static_cast<int>(mediaPlan.state))
                    + " writes=" + std::to_string(mediaPlan.writes.size()));
            }
        }
    }

    void Controller::ProcessTrayDdcWrites()
    {
        while (auto request = trayDdcWrites_.TakeNext())
        {
            if (!AllowsSideEffects(request->generation) || profileDetectionActive_) continue;
            auto config = request->actionConfig ? *request->actionConfig : Config();
            DdcCancellationSource cancellation; auto token = cancellation.Begin();
            std::weak_ptr<Controller> weak = shared_from_this();
            DdcControlService service([this](std::wstring const& key) { return ddcBackends_.Lookup(key); },
                [weak, generation = request->generation]
                { if (auto current = weak.lock()) return current->AllowsSideEffects(generation); return false; });
            auto result = service.Write(config, request->displayId, request->code, request->value,
                request->linkAllDisplays.value_or(config.linkAllDisplays), token);
            displayDiagnostics_->RecordBatch(config.displays, result, DiagnosticOperationKind::Write);
            if (!result.success || !AllowsSideEffects(request->generation))
            {
                if (!request->projectedTargetDisplayIds.empty())
                {
                    std::scoped_lock lock(mediaKeyMutex_);
                    if (AllowsSideEffects(request->generation))
                        mediaKeyRouter_.OnWriteFinished(request->code,
                            request->projectedTargetDisplayIds, request->value);
                }
                continue;
            }
            if (request->actionConfig)
            {
                auto persisted = Config();
                for (auto const& item : result.items)
                {
                    if (!item.success) continue;
                    auto source = FindDisplayById(config.displays, item.displayId);
                    auto destination = FindDisplayById(persisted.displays, item.displayId);
                    if (!source || !destination) continue;
                    auto const& from = config.displays[*source];
                    auto& to = persisted.displays[*destination];
                    if (item.code == DdcVcpCode::Brightness)
                    { to.brightnessValue = from.brightnessValue; to.brightnessMax = from.brightnessMax; }
                    else if (item.code == DdcVcpCode::Contrast)
                    { to.contrastValue = from.contrastValue; to.contrastMax = from.contrastMax; }
                    else
                    { to.volumeValue = from.volumeValue; to.volumeMax = from.volumeMax; }
                }
                config = std::move(persisted);
            }
            try { config.Save(); }
            catch (...)
            {
                trayDdcWrites_.CancelPending();
                static_cast<void>(trayDdcWrites_.TakeNext());
                Enqueue([weak] { if (auto current = weak.lock()) current->EnterSafeStateAfterSaveFailure(); });
                return;
            }
            if (!AllowsSideEffects(request->generation)) continue;
            {
                std::scoped_lock mediaLock(mediaKeyMutex_);
                if (!AllowsSideEffects(request->generation)) continue;
                { std::scoped_lock lock(configMutex_); config_ = std::move(config); }
                mediaKeyRouter_.OnWriteFinished(request->code,
                    request->projectedTargetDisplayIds, request->value);
            }
            Enqueue([weak, generation = request->generation]
            {
                if (auto current = weak.lock(); current && current->AllowsSideEffects(generation))
                    current->RefreshTrayDdcControls();
            });
        }
    }

    void Controller::RefreshTrayDdcControls()
    {
        if (!trayIcon_) return;
        std::vector<TrayDdcItem> items;
        auto config = Config();
        auto backend = ddcBackends_.Lookup(NativeDdcBackendKey);
        auto trust = backend ? backend->TopologyTrust() : DisplayTopologyTrust::IncompleteOrUnavailable;
        for (auto const& control : BuildDdcTrayControls(config, trust))
            items.push_back({ control.displayId, control.displayName, control.code, control.label,
                control.value, control.maximum, control.hasValue, control.mixed, control.linked,
                !control.displayId.empty() });
        trayIcon_->SetDdcItems(std::move(items));
    }

    DiagnosticSnapshot Controller::BuildDiagnosticSnapshot()
    {
        auto config = Config();
        DiagnosticSnapshot snapshot;
        snapshot.about = aboutInfo_;
        snapshot.schemaVersion = CurrentAppConfigSchemaVersion;
        snapshot.safeMode = config.displayConfigurationSafeMode || !sideEffectGate_.AllowsSideEffects();
        snapshot.detailedRecordingEnabled = config.detailedDiagnosticRecording;
        auto now = NowMilliseconds();
        for (auto const& profile : config.collaborationProfiles)
        {
            DiagnosticProfileSummary item;
            item.anonymousIndex = diagnosticAliases_.Profile(profile.id);
            item.enabled = profile.coordinationEnabled;
            item.endpointBound = !profile.peerEndpointId.empty();
            item.heartbeat = diagnosticHeartbeats_.State(profile.id, profile.peerEndpointId, now);
            item.connected = item.heartbeat == DiagnosticHeartbeatState::Recent;
            snapshot.profiles.push_back(item);
        }
        snapshot.usb = { config.usbSwitch.enabled, !config.usbSwitch.deviceLocalReference.empty(),
            config.usbSwitch.displayInputs.size(), config.usbSwitch.collaborationWakeEnabled };
        auto backend = ddcBackends_.Lookup(NativeDdcBackendKey);
        if (backend)
        {
            snapshot.backend.availability = backend->Status().availability;
            snapshot.backend.topologyTrust = backend->TopologyTrust();
            snapshot.backend.enumerateSupported = true;
            snapshot.backend.readSupported = true;
            snapshot.backend.writeSupported = true;
        }
        snapshot.displays = displayDiagnostics_->Snapshot(config.displays, &diagnosticAliases_);
        if (snapshot.detailedRecordingEnabled) snapshot.sessions = DiagnosticEventSnapshot();
        return snapshot;
    }

    void Controller::OnDisplayTopologyChanged()
    {
        if (disposed_) return;
        if (startupTask_.Pending())
        {
            startupTask_.Invalidate();
            return;
        }
        manualSwitch_.RevokeWrites();
        ++sideEffectGeneration_;
        trayDdcWrites_.CancelPending();
        ddcBackends_.InvalidateTopology();
        ApplyConfiguration(false);
        if (settingsWindow_)
        {
            auto projected = settingsWindow_.as<::winrt::DisplaySwitcher::Native::SettingsWindow>();
            get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->ReloadConfiguration(Config());
        }
    }

    void Controller::CheckNetworkAccess(AppConfig const& workingConfig,
        std::function<void(bool, std::wstring const&)> completed)
    {
        if (disposed_ || workingConfig.displayConfigurationSafeMode ||
            !IsValidDisplayId(workingConfig.localEndpointId) ||
            workingConfig.listenPort < 1 || workingConfig.listenPort > 65535)
        {
            if (completed) completed(false, ::DisplaySwitcher::Native::UiText(L"本机协同配置不完整，未启动网络监听。"));
            return;
        }
        auto port = workingConfig.listenPort;
        std::weak_ptr<Controller> weak = shared_from_this();
        std::thread([weak, port, completed = std::move(completed)]() mutable
        {
            auto self = weak.lock();
            auto ready = self && !self->disposed_ && self->EnsurePeerListening(port);
            if (ready) self->networkAccessPrepared_ = true;
            auto message = ready
                ? L""
                : ::DisplaySwitcher::Native::UiText(L"无法启动网络服务，请检查端口占用或网络权限。");
            if (self && !self->disposed_)
                self->Enqueue([completed = std::move(completed), ready, message = std::move(message)]() mutable
                {
                    if (completed) completed(ready, message);
                });
        }).detach();
    }

    void Controller::BeginProfileDetection(AppConfig const& workingConfig, std::wstring const& profileId,
        std::function<void(ProfileDetectionResult const&)> completed)
    {
        if (disposed_) return;
        if (profileDetection_)
        {
            profileDetection_->session.Cancel();
            CompleteProfileDetection({ ProfileDetectionOutcome::NoResponse });
        }
        auto generation = ++profileDetectionGeneration_;
        if (!IsPeerListening(workingConfig.listenPort))
        {
            if (completed) completed({ ProfileDetectionOutcome::NetworkNotReady });
            return;
        }
        auto profile = workingConfig.FindCollaborationProfile(profileId);
        auto inspection = workingConfig.InspectProfile(profileId);
        auto complete = profile && inspection.complete && !workingConfig.displayConfigurationSafeMode &&
            IsValidDisplayId(workingConfig.localEndpointId) && workingConfig.listenPort >= 1 && workingConfig.listenPort <= 65535;
        PendingProfileDetection pending;
        pending.workingConfig = workingConfig;
        if (profile) pending.profile = *profile;
        pending.completed = std::move(completed);
        pending.generation = generation;
        profileDetection_ = std::move(pending);
        v2KeyCache_.Clear();
        profileDetectionReplayCache_.Clear();
        auto action = profileDetection_->session.Start(NowMilliseconds(), complete,
            profile ? profile->peerEndpointId : std::wstring{}, NewEventId());
        if (action.kind == ProfileDetectionAction::Kind::Complete)
        {
            ApplyProfileDetectionAction(std::move(action));
            return;
        }

        profileDetectionActive_ = true;
        // Detection can end without reloading the configuration (e.g. timeout).
        // End the event here without dispatching more sends or hardware actions.
        manualSwitch_.Pause(v2StateMachine_.get(), NowMilliseconds());
        ++sideEffectGeneration_;
        v2HealthProbes_.clear();
        WriteDiagnostic("profile_detection.started");
        StopPeerHealthCheck();
        ApplyProfileDetectionAction(std::move(action));
    }

    void Controller::AdvanceProfileDetection(uint64_t generation)
    {
        if (!profileDetection_ || profileDetection_->generation != generation) return;
        auto action = profileDetection_->session.Advance(NowMilliseconds());
        if (action.kind == ProfileDetectionAction::Kind::Complete &&
            action.result.outcome == ProfileDetectionOutcome::NoResponse)
            WriteDiagnostic("profile_detection.response_timeout");
        ApplyProfileDetectionAction(std::move(action));
    }

    void Controller::ApplyProfileDetectionAction(ProfileDetectionAction action)
    {
        if (!profileDetection_) return;
        if (action.kind == ProfileDetectionAction::Kind::Complete)
        {
            CompleteProfileDetection(action.result);
            return;
        }
        if (!peer_ || !peer_->IsRunning()) return;
        auto config = profileDetection_->workingConfig;
        auto profile = profileDetection_->profile;
        auto generation = profileDetection_->generation;
        if (action.kind != ProfileDetectionAction::Kind::SendV2Probe) return;
        V2Message message;
        message.type = L"status_probe";
        message.eventId = action.eventId;
        message.sourceEndpointId = config.localEndpointId;
        message.targetEndpointId.reset();
        message.sourcePlatform = L"windows";
        message.timestamp = static_cast<int64_t>(UdpPeer::TimestampNow());
        message.nonce = GenerateV2Nonce();
        auto sendStarted = std::chrono::steady_clock::now();
        std::weak_ptr<Controller> weak = shared_from_this();
        profileDetectionProbeOperation_.Start(
            [weak, message = std::move(message), profile = std::move(profile), generation]
            (ProfileDetectionAsyncOperation::IsCanceled const& canceled) mutable
            {
                auto self = weak.lock();
                if (!self || self->disposed_ || self->profileDetectionGeneration_ != generation || canceled()) return true;
                message = CreateStatusProbe(message.sourceEndpointId, message.eventId, message.timestamp,
                    message.nonce, profile.pairingCode,
                    [self](std::wstring const& pairingCode, std::wstring const& endpointId)
                    { return self->v2KeyCache_.Get(pairingCode, endpointId); });
                if (self->disposed_ || self->profileDetectionGeneration_ != generation || canceled()) return true;
                return self->peer_->SendRaw(SerializeV2Message(message), profile.peerHost, profile.peerPort, false,
                    [weak, generation, canceled]
                    {
                        auto current = weak.lock();
                        return current && !current->disposed_ && current->profileDetectionActive_ &&
                            current->profileDetectionGeneration_.load() == generation && !canceled();
                    });
            },
            [weak](std::function<void()> completion)
            {
                if (auto self = weak.lock()) self->Enqueue(std::move(completion));
            },
            [weak, generation, sendStarted](bool succeeded)
            {
                auto value = weak.lock();
                if (!value || !value->profileDetection_ || value->profileDetection_->generation != generation) return;
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - sendStarted).count();
                WriteDiagnostic("profile_detection.send_completed success=" + std::to_string(succeeded ? 1 : 0) +
                    " elapsed_ms=" + std::to_string(elapsed));
                if (!succeeded)
                {
                    value->CompleteProfileDetection({ ProfileDetectionOutcome::SendFailed });
                    return;
                }
                value->profileDetection_->session.MarkProbeSent(NowMilliseconds());
                std::thread([weak, generation]
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(ProfileDetectionSession::ProbeTimeoutMilliseconds));
                    if (auto self = weak.lock(); self && !self->disposed_)
                        self->Enqueue([weak, generation]
                        { if (auto current = weak.lock()) current->AdvanceProfileDetection(generation); });
                }).detach();
            });
    }

    void Controller::CompleteProfileDetection(ProfileDetectionResult const& result)
    {
        if (!profileDetection_) return;
        auto finalResult = result;
        if (finalResult.outcome == ProfileDetectionOutcome::V2Available)
        {
            auto activeConfig = Config();
            auto activeProfile = activeConfig.FindCollaborationProfile(profileDetection_->profile.id);
            if (!activeProfile || activeProfile->peerHost != profileDetection_->profile.peerHost ||
                activeProfile->peerPort != profileDetection_->profile.peerPort ||
                !SamePairingCode(activeProfile->pairingCode, profileDetection_->profile.pairingCode) ||
                !IsValidDisplayId(finalResult.observedEndpointId) ||
                !ApplyAuthenticatedPeerRoute(profileDetection_->profile.id,
                    finalResult.observedEndpointId, configurationGeneration_.load()))
                finalResult.outcome = ProfileDetectionOutcome::RouteSaveFailed;
        }
        auto completed = std::move(profileDetection_->completed);
        auto wasActive = profileDetectionActive_.exchange(false);
        ++profileDetectionGeneration_;
        profileDetectionProbeOperation_.Cancel();
        profileDetection_->session.Cancel();
        profileDetection_.reset();
        profileDetectionReplayCache_.Clear();
        v2KeyCache_.Clear();
        if (wasActive && !Config().EnabledStatusProbeProfiles().empty()) StartPeerHealthCheck();
        if (completed) completed(finalResult);
    }

    void Controller::ShowSettings(DdcEnumerationResult const* initialEnumeration)
    {
        if (disposed_) return;
        if (startupTask_.Pending())
        {
            startupSettingsRequested_ = true;
            return;
        }
        if (settingsWindow_)
        {
            auto projected = settingsWindow_.as<::winrt::DisplaySwitcher::Native::SettingsWindow>();
            get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->ShowWindow();
            return;
        }
        auto projected = make<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>();
        settingsWindow_ = projected;
        std::weak_ptr<Controller> weak = shared_from_this();
        get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->Initialize(Config(),
            [weak](AppConfig const& config) -> bool
            {
                if (auto self = weak.lock())
                {
                    auto published = config;
                    try
                    {
                        published = PersistSettingsForPublication(config,
                            [](AppConfig const& candidate) { candidate.Save(); },
                            [&] { self->manualSwitch_.Reset(); });
                    }
                    catch (...)
                    {
                        self->EnterSafeStateAfterSaveFailure();
                        self->ShowError(::DisplaySwitcher::Native::UiText(L"保存设置失败"), ::DisplaySwitcher::Native::UiText(L"无法写入设置文件；自动协同和硬件操作已安全停用。"));
                        return false;
                    }
                    { std::scoped_lock lock(self->configMutex_); self->config_ = published; }
                    if (!self->usbLearningActive_) self->ApplyConfiguration();
                    return true;
                }
                return false;
            },
            [weak]
            {
                if (auto self = weak.lock())
                    return EnumerateDdcMonitors(self->ddcBackends_.Lookup(NativeDdcBackendKey));
                return DdcEnumerationResult{ false, DdcErrorKind::Canceled, ::DisplaySwitcher::Native::UiText(L"应用正在退出"), {}, false };
            },
            [weak](AppConfig& config, std::vector<std::wstring> const& displayIds,
                DdcCancellationToken const& cancellation)
            {
                if (auto self = weak.lock())
                {
                    if (self->profileDetectionActive_) { DdcControlBatchResult result; result.canceled = true; return result; }
                    DdcControlService service([self](std::wstring const& key) { return self->ddcBackends_.Lookup(key); },
                        [weak] { if (auto value = weak.lock()) return value->sideEffectGate_.AllowsSideEffects(); return false; });
                    auto result = service.Read(config, displayIds, cancellation);
                    self->displayDiagnostics_->RecordBatch(config.displays, result, DiagnosticOperationKind::Read);
                    return result;
                }
                DdcControlBatchResult result; result.canceled = true; return result;
            },
            [weak](AppConfig& config, std::wstring const& displayId, DdcVcpCode code, int value,
                bool linkAllDisplays, DdcCancellationToken const& cancellation)
            {
                if (auto self = weak.lock())
                {
                    if (self->profileDetectionActive_) { DdcControlBatchResult result; result.canceled = true; return result; }
                    DdcControlService service([self](std::wstring const& key) { return self->ddcBackends_.Lookup(key); },
                        [weak] { if (auto current = weak.lock()) return current->sideEffectGate_.AllowsSideEffects(); return false; });
                    auto result = service.Write(config, displayId, code, value, linkAllDisplays, cancellation);
                    self->displayDiagnostics_->RecordBatch(config.displays, result, DiagnosticOperationKind::Write);
                    return result;
                }
                DdcControlBatchResult result; result.canceled = true; return result;
            },
            [weak](std::vector<DisplayConfig> const& displays)
            {
                auto self = weak.lock(); if (!self || !self->sideEffectGate_.AllowsSideEffects()) return false;
                auto config = self->Config();
                for (auto const& source : displays)
                {
                    auto target = FindDisplayById(config.displays, source.id); if (!target) continue;
                    auto& destination = config.displays[*target];
                    destination.brightnessValue = source.brightnessValue; destination.brightnessMax = source.brightnessMax;
                    destination.contrastValue = source.contrastValue; destination.contrastMax = source.contrastMax;
                    destination.volumeValue = source.volumeValue; destination.volumeMax = source.volumeMax;
                }
                try { config.Save(); }
                catch (...)
                {
                    self->EnterSafeStateAfterSaveFailure();
                    self->ShowError(::DisplaySwitcher::Native::UiText(L"保存 DDC 缓存失败"), ::DisplaySwitcher::Native::UiText(L"无法安全保存 DDC 估计值；自动协同和硬件操作已停用。"));
                    return false;
                }
                { std::scoped_lock lock(self->configMutex_); self->config_ = std::move(config); }
                return true;
            },
            [weak](AppConfig const& config, std::function<void(bool, std::wstring const&)> completed)
            {
                if (auto self = weak.lock()) self->CheckNetworkAccess(config, std::move(completed));
            },
            [weak]
            {
                if (auto self = weak.lock()) self->statusProbeErrorOrder_.ConnectionStatusChanged();
            },
            [weak](AppConfig const& config, std::wstring const& profileId,
                std::function<void(ProfileDetectionResult const&)> completed)
            {
                if (auto self = weak.lock()) self->BeginProfileDetection(config, profileId, std::move(completed));
            },
            [weak]
            {
                if (auto self = weak.lock(); self && self->profileDetection_)
                {
                    self->profileDetection_->completed = {};
                    self->CompleteProfileDetection({ ProfileDetectionOutcome::NoResponse });
                }
            },
            [weak] { if (auto self = weak.lock()) self->BeginUsbLearning(); },
            [weak] { if (auto self = weak.lock()) self->EndUsbLearning(); },
            [weak]
            {
                if (auto self = weak.lock()) return self->BuildDiagnosticSnapshot();
                return DiagnosticSnapshot{};
            },
            displayDiagnostics_,
            [weak]
            {
                if (auto self = weak.lock())
                {
                    if (self->profileDetection_)
                    {
                        self->profileDetection_->completed = {};
                        self->CompleteProfileDetection({ ProfileDetectionOutcome::NoResponse });
                    }
                    self->settingsWindow_ = nullptr;
                }
            }, initialEnumeration);
        {
            std::scoped_lock lock(stateMutex_);
            get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->SetConnectionStatus(
                peerConnectionStatus_, peerConnected_);
        }
        get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->SetLanguageChanged([weak]
        {
            if (auto self = weak.lock())
            {
                self->RefreshTrayDdcControls();
                if (self->trayIcon_) self->trayIcon_->RefreshLanguage();

            }
        });
        get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->ShowWindow();
    }

    void Controller::SetStatus(UiMessage const& text)
    {
        if (disposed_) return;
        if (dispatcher_.HasThreadAccess()) trayIcon_->SetStatus(text);
        else Enqueue([weak = weak_from_this(), text]
        {
            if (auto self = weak.lock(); self && !self->disposed_ && self->trayIcon_) self->trayIcon_->SetStatus(text);
        });
    }

    void Controller::SetPeerConnectionStatus(UiMessage const& text, bool connected)
    {
        if (disposed_) return;
        if (!dispatcher_.HasThreadAccess())
        {
            Enqueue([weak = weak_from_this(), text, connected]
            {
                if (auto self = weak.lock()) self->SetPeerConnectionStatus(text, connected);
            });
            return;
        }
        statusProbeErrorOrder_.ConnectionStatusChanged();
        PublishPeerConnectionStatus(text, connected);
    }

    void Controller::PublishPeerConnectionStatus(UiMessage const& text, bool connected)
    {
        {
            std::scoped_lock lock(stateMutex_);
            peerConnectionStatus_ = text;
            peerConnected_ = connected;
        }
        if (settingsWindow_)
        {
            auto projected = settingsWindow_.as<::winrt::DisplaySwitcher::Native::SettingsWindow>();
            get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->SetConnectionStatus(text, connected);
        }
    }

    void Controller::ShowError(std::wstring const& title, std::wstring const& message)
    {
        if (disposed_) return;
        if (dispatcher_.HasThreadAccess()) trayIcon_->ShowBalloon(title, message);
        else Enqueue([weak = weak_from_this(), title, message]
        {
            if (auto self = weak.lock(); self && !self->disposed_ && self->trayIcon_) self->trayIcon_->ShowBalloon(title, message);
        });
    }

    void Controller::Enqueue(std::function<void()> action)
    {
        if (!disposed_) dispatcher_.TryEnqueue([action = std::move(action)] { action(); });
    }

    std::wstring Controller::NewEventId()
    {
        GUID guid{}; check_hresult(CoCreateGuid(&guid)); wchar_t value[40]{}; StringFromGUID2(guid, value, ARRAYSIZE(value));
        std::wstring result(value); if (!result.empty() && result.front() == L'{') result = result.substr(1, result.size() - 2);
        std::transform(result.begin(), result.end(), result.begin(), ::towlower); return result;
    }

    void Controller::Dispose()
    {
        if (disposed_.exchange(true)) return;
        manualSwitch_.RevokeWrites();
        startupTask_.Cancel();
        ++sideEffectGeneration_;
        sideEffectGate_.Block();
        manualSwitch_.Reset();
        trayDdcWrites_.CancelPending();
        {
            std::scoped_lock lock(mediaKeyMutex_);
            mediaKeyEvents_.clear();
            mediaKeyRouter_.ResetPending();
        }
        diagnosticHeartbeats_.Reset();
        StopPeerHealthCheck();
        if (peer_)
        {
            std::scoped_lock lock(peerLifecycleMutex_);
            peer_->Stop();
        }
        if (settingsWindow_)
        {
            auto projected = settingsWindow_.as<::winrt::DisplaySwitcher::Native::SettingsWindow>();
            get_self<::winrt::DisplaySwitcher::Native::implementation::SettingsWindow>(projected)->CloseForExit();
            settingsWindow_ = nullptr;
        }
        // Detached handover work holds a shared Controller reference. Keep the stopped
        // peer and watcher alive until that work releases the Controller, avoiding a
        // use-after-free during application shutdown.
        trayIcon_.reset();
    }
}
