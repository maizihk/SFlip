#include "pch.h"
#include "Localization.h"
#include "Diagnostics.h"
#include "InputSourceControl.h"

namespace DisplaySwitcher::Native
{
    bool ManualSwitchLifetime::Begin(AppConfig const& config, std::wstring const& profileId,
        std::wstring const& eventId)
    {
        ManualSwitchProfileBinding next;
        if (!next.Bind(config, profileId, eventId)) return false;
        Retire();
        binding_ = std::move(next);
        token_ = cancellation_.Begin();
        sendEventId_ = eventId;
        sendGate_.Begin(sendEventId_, binding_.EndpointId());
        return true;
    }

    void ManualSwitchLifetime::Retire()
    {
        RevokeWrites();
        if (!sendEventId_.empty()) sendGate_.CancelRegular(sendEventId_);
        sendEventId_.clear();
        binding_.Clear();
    }

    void ManualSwitchLifetime::RetireUnless(std::wstring const& activeEventId)
    {
        // The state machine stores the exact ID of the action that started it.
        if (!sendEventId_.empty() && sendEventId_ != activeEventId) Retire();
    }

    void ManualSwitchLifetime::ObserveInboundHandover(std::vector<V2Action> const& actions,
        std::wstring const& sourceEndpointId)
    {
        // An accepted inbound request takes ownership even if it reused the
        // outbound event ID. Rejected and duplicate requests do not.
        auto wake = std::find_if(actions.begin(), actions.end(), [](auto const& action)
            { return action.kind == V2Action::Kind::RequestWake; });
        if (wake == actions.end()) return;
        RevokeWrites();
        sendGate_.Begin(wake->eventId, sourceEndpointId, true);
        binding_.Clear();
        sendEventId_ = wake->eventId;
        token_ = cancellation_.Begin();
    }

    std::vector<V2Action> ManualSwitchLifetime::CompleteWake(V2StateMachine& machine,
        DdcCancellationToken const& token, int64_t nowMs, std::wstring const& eventId, bool success) const
    {
        if (token.IsCanceled()) return {};
        return machine.OnWakeCompleted(nowMs, eventId, success);
    }

    std::vector<V2Action> ManualSwitchLifetime::CompleteSwitch(V2StateMachine& machine,
        DdcCancellationToken const& token, int64_t nowMs, std::wstring const& eventId, bool success) const
    {
        if (token.IsCanceled() || !binding_.MatchesEvent(eventId)) return {};
        return machine.OnSwitchCompleted(nowMs, eventId, success);
    }

    void ManualSwitchLifetime::Pause(V2StateMachine* machine, int64_t nowMs)
    {
        Retire();
        if (machine) machine->OnConfigurationChanged(nowMs);
    }

    void ManualSwitchLifetime::Reset()
    {
        Retire();
        sendGate_.Reset();
    }

    InputSourceActionPlan PrepareInputSourceActionPlan(AppConfig const& config,
        DdcEnumerationResult const& enumeration)
    {
        InputSourceActionPlan plan{ config };
        if (config.displayConfigurationSafeMode)
        {
            plan.error = ::DisplaySwitcher::Native::UiText(L"显示器配置处于安全状态");
            return plan;
        }
        if (!enumeration.IsTrustedNonEmptySnapshot())
        {
            plan.error = enumeration.topologyTrust == DisplayTopologyTrust::RemoteSessionLimited
                ? ::DisplaySwitcher::Native::UiText(L"远程桌面会话中不执行物理显示器输入源切换")
                : ::DisplaySwitcher::Native::UiText(L"当前物理显示拓扑不完整，未执行输入源切换");
            return plan;
        }

        auto reconciled = ReconcileDisplayConfigurations(
            config.displays, enumeration.monitors, enumeration.topologyTrust);
        plan.config.displays = std::move(reconciled.displays);
        plan.topologyTrusted = true;
        return plan;
    }

    InputSourceWriteResult WriteInputSourceWithOneRefresh(IInputSourceTransport& transport,
        std::wstring const& monitorId, int value, DdcCancellationToken const& cancellation)
    {
        if (!IsValidInputSourceValue(value))
            return { false, DdcErrorKind::InvalidValue, ::DisplaySwitcher::Native::UiText(L"缺少有效输入源映射") };
        if (cancellation.IsCanceled())
            return { false, DdcErrorKind::Canceled, ::DisplaySwitcher::Native::UiText(L"操作已取消") };
        auto result = transport.WriteInputSource(monitorId, value, cancellation);
        if (!result.success && !cancellation.IsCanceled()
            && (result.error == DdcErrorKind::WriteFailed || result.error == DdcErrorKind::MonitorUnavailable))
            result = transport.WriteInputSource(monitorId, value, cancellation);
        return result;
    }

    InputSourceSwitchService::InputSourceSwitchService(IInputSourceTransport* transport,
        std::function<bool()> sideEffectsAllowed) :
        transport_(transport), sideEffectsAllowed_(std::move(sideEffectsAllowed))
    {
    }

    bool InputSourceSwitchService::Allowed(AppConfig const& config,
        DdcCancellationToken const& cancellation) const
    {
        return !config.displayConfigurationSafeMode && !cancellation.IsCanceled()
            && (!sideEffectsAllowed_ || sideEffectsAllowed_());
    }

    ActionResult InputSourceSwitchService::SwitchDisplaysToMac(AppConfig const& config,
        DdcCancellationToken const& cancellation, DisplayActionObserver observer) const
    {
        auto started = GetTickCount64();
        if (!config.HasDisplayConfiguration())
            return { false, ::DisplaySwitcher::Native::UiText(L"显示器配置不完整，未执行切换") };
        if (!Allowed(config, cancellation))
            return { false, ::DisplaySwitcher::Native::UiText(L"输入源切换已取消或被安全状态阻断") };

        std::wstring errors;
        bool topologyChanged{};
        size_t completed{};
        for (auto const& display : config.displays)
        {
            if (topologyChanged || !Allowed(config, cancellation)) break;
            ActionResult item;
            DdcErrorKind itemError{ DdcErrorKind::None };
            if (!IsValidInputSourceValue(display.macInput))
            {
                itemError = DdcErrorKind::InvalidValue;
                item = { false, L"missing_mapping" };
            }
            else if (!IsDisplayDdcResolved(display))
            {
                itemError = display.bindingStatus == DisplayBindingStatus::Ambiguous
                    || display.bindingStatus == DisplayBindingStatus::NeedsConfirmation
                    ? DdcErrorKind::AmbiguousMonitor : DdcErrorKind::MonitorUnavailable;
                item = { false, display.bindingMessage.empty()
                    ? ::DisplaySwitcher::Native::UiText(L"显示器未唯一绑定到当前物理目标") : display.bindingMessage };
            }
            else if (!transport_)
            {
                itemError = DdcErrorKind::BackendUnavailable;
                item = { false, ::DisplaySwitcher::Native::UiText(L"Windows 原生输入源传输不可用") };
            }
            else
            {
                auto status = transport_->Status();
                if (status.availability != DdcAvailability::Available)
                {
                    itemError = status.availability == DdcAvailability::Unsupported
                        ? DdcErrorKind::Unsupported : DdcErrorKind::BackendUnavailable;
                    item = { false, status.message.empty()
                        ? ::DisplaySwitcher::Native::UiText(L"Windows 原生输入源传输暂时不可用") : status.message };
                }
                else
                {
                    auto write = Allowed(config, cancellation)
                        ? WriteInputSourceWithOneRefresh(*transport_, display.nativeMonitorId,
                            display.macInput, cancellation)
                        : InputSourceWriteResult{ false, DdcErrorKind::Canceled, ::DisplaySwitcher::Native::UiText(L"操作已取消") };
                    auto currentGeneration = transport_->TopologyGeneration();
                    topologyChanged = write.error == DdcErrorKind::TopologyChanged
                        || (write.success && write.topologyGeneration != 0
                            && write.topologyGeneration != currentGeneration);
                    itemError = topologyChanged ? DdcErrorKind::TopologyChanged : write.error;
                    item = topologyChanged
                        ? ActionResult{ false, ::DisplaySwitcher::Native::UiText(L"显示拓扑已变化，旧句柄结果已丢弃") }
                        : ActionResult{ write.success, write.message };
                }
            }
            if (observer) observer(display, item.success, item.success ? DdcErrorKind::None : itemError);
            ++completed;
            if (!item.success)
            {
                if (!errors.empty()) errors += L"；";
                errors += UiFormat(L"{name}：{error}", {{L"name", display.name.empty() ? UiFormat(L"显示器 {number}", {{L"number", L"1"}}) : display.name}, {L"error", item.error}});
            }
        }
        if (topologyChanged && completed < config.displays.size())
        {
            if (!errors.empty()) errors += L"；";
            errors += ::DisplaySwitcher::Native::UiText(L"显示拓扑已变化，剩余操作已停止");
        }
        else if (!Allowed(config, cancellation) && completed < config.displays.size())
        {
            if (!errors.empty()) errors += L"；";
            errors += ::DisplaySwitcher::Native::UiText(L"输入源切换已取消，剩余操作已停止");
        }
        auto result = ActionResult{ errors.empty() && completed == config.displays.size(), std::move(errors) };
        WriteDiagnostic("display.switch_complete success=" + std::to_string(result.success ? 1 : 0)
            + " count=" + std::to_string(completed)
            + " duration_ms=" + std::to_string(GetTickCount64() - started));
        return result;
    }

    ActionResult SwitchDisplaysToMac(AppConfig const& config, IInputSourceTransport* transport,
        DisplayActionObserver observer)
    {
        DdcCancellationSource cancellation;
        return InputSourceSwitchService(transport).SwitchDisplaysToMac(
            config, cancellation.Begin(), std::move(observer));
    }
}
