#include "pch.h"
#include "V2StateMachine.h"

namespace
{
    constexpr int64_t RetryMilliseconds = 150;
    constexpr int64_t FallbackMilliseconds = 600;
    constexpr int64_t EventValidityMilliseconds = 10000;
    constexpr int MaximumRequests = 4;

    bool Equal(std::wstring const& left, std::wstring const& right) { return _wcsicmp(left.c_str(), right.c_str()) == 0; }
    template<typename T> void Append(std::vector<T>& target, std::vector<T> source)
    {
        target.insert(target.end(), std::make_move_iterator(source.begin()), std::make_move_iterator(source.end()));
    }
}

namespace DisplaySwitcher::Native
{
    V2StateMachine::V2StateMachine(V2StateInitial initial) :
        localEndpointId_(std::move(initial.localEndpointId)), coordinationEnabled_(initial.coordinationEnabled),
        state_(initial.state), activeEventId_(std::move(initial.activeEventId)),
        lockedTargetEndpointId_(std::move(initial.lockedTargetEndpointId)), enabledTargets_(std::move(initial.enabledTargets))
    {
    }

    bool IsManualHandoverMessage(std::wstring const& type) noexcept
    {
        return type == L"handover_request" || type == L"target_ready" ||
            type == L"committed" || type == L"cancelled";
    }

    bool CanConsumeManualHandover(uint64_t receivedGeneration, uint64_t currentGeneration,
        bool detectionActive) noexcept
    {
        return !detectionActive && receivedGeneration == currentGeneration;
    }

    bool IsRetiredPeerRoute(std::wstring const& previousEndpointId, std::wstring const& newEndpointId,
        std::vector<V2Target> const& currentTargets)
    {
        return !previousEndpointId.empty() && !Equal(previousEndpointId, newEndpointId) &&
            std::none_of(currentTargets.begin(), currentTargets.end(), [&](auto const& target)
                { return Equal(target.endpointId, previousEndpointId); });
    }

    bool V2StateMachine::AcceptsManualSendError(V2Action const& action) const
    {
        if (activeEventId_.empty() || !Equal(activeEventId_, action.eventId) ||
            !Equal(lockedTargetEndpointId_, action.endpointId)) return false;
        // A terminal datagram is still allowed to send, but its error cannot
        // replace the result of an event that has already ended locally.
        return (action.type == L"handover_request" && state_ == V2CoordinatorState::AwaitingReady &&
                readyDirection_ != ReadyDirection::Inbound) ||
            (action.type == L"target_ready" && state_ == V2CoordinatorState::AwaitingCommit);
    }

    V2Target const* V2StateMachine::FindTarget(std::wstring const& endpointId) const
    {
        auto found = std::find_if(enabledTargets_.begin(), enabledTargets_.end(), [&](auto const& target) { return Equal(target.endpointId, endpointId); });
        return found == enabledTargets_.end() ? nullptr : &*found;
    }

    bool V2StateMachine::Seen(std::wstring const& type, std::wstring const& endpointId, std::wstring const& eventId)
    {
        auto key = type + L"|" + endpointId + L"|" + eventId;
        return !seenMessages_.insert(std::move(key)).second;
    }

    bool V2StateMachine::EventExpired(int64_t nowMs) const
    {
        return eventStartedMs_ && nowMs > *eventStartedMs_ + EventValidityMilliseconds;
    }

    void V2StateMachine::CancelTimers()
    {
        eventStartedMs_.reset(); retryDueMs_.reset(); fallbackDueMs_.reset();
        requestCount_ = 0; nextRetryOrdinal_ = 0;
    }

    std::vector<V2Action> V2StateMachine::Clear(std::wstring const& reason, V2CoordinatorState finalState)
    {
        CancelTimers(); activeEventId_.clear(); lockedTargetEndpointId_.clear(); incomingIntent_.clear(); state_ = finalState;
        readyDirection_ = ReadyDirection::Unspecified;
        return { { V2Action::Kind::ClearEvent, {}, {}, {}, reason } };
    }

    std::vector<V2Action> V2StateMachine::OnStatusProbe(int64_t, std::wstring const& endpointId, std::wstring const& eventId, bool authenticated)
    {
        if (!coordinationEnabled_ || !authenticated) return {};
        return { { V2Action::Kind::SetPeerReachable, {}, {}, endpointId, {}, {}, {}, {}, true },
            { V2Action::Kind::SendMessage, L"status_response", eventId, endpointId } };
    }

    std::vector<V2Action> V2StateMachine::StartDirected(int64_t nowMs, std::wstring const& endpointId, std::wstring const& eventId, std::wstring const& intent)
    {
        auto target = FindTarget(endpointId);
        if (!coordinationEnabled_ || !target || target->protocolVersion != 2) return {};
        CancelTimers(); activeEventId_ = eventId; lockedTargetEndpointId_ = endpointId; incomingIntent_ = intent;
        readyDirection_ = ReadyDirection::Outbound;
        state_ = target->reachable ? V2CoordinatorState::AwaitingReady : V2CoordinatorState::Switching;
        requestCount_ = 1;
        if (target->reachable)
        {
            eventStartedMs_ = nowMs;
            nextRetryOrdinal_ = 1;
            retryDueMs_ = nowMs + RetryMilliseconds;
            fallbackDueMs_ = nowMs + FallbackMilliseconds;
        }
        auto actions = std::vector<V2Action>{ { V2Action::Kind::LockTarget, {}, {}, endpointId },
            { V2Action::Kind::SendMessage, L"handover_request", eventId, endpointId, {}, intent } };
        if (!target->reachable)
        {
            actions.push_back({ V2Action::Kind::PromptManualSelection, {}, eventId, endpointId, L"peer_unavailable" });
            Append(actions, Clear(L"peer_unavailable", V2CoordinatorState::Cancelled));
        }
        return actions;
    }

    std::vector<V2Action> V2StateMachine::OnManualSelect(int64_t nowMs, std::wstring const& endpointId, std::wstring const& eventId)
    {
        return StartDirected(nowMs, endpointId, eventId, L"manual");
    }

    std::vector<V2Action> V2StateMachine::OnWakeDisplay(int64_t, std::wstring const& endpointId, std::wstring const& eventId, bool authenticated)
    {
        if (!authenticated) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"authentication_failed" } };
        if (Seen(L"wake_display", endpointId, eventId)) return { { V2Action::Kind::IgnoreMessage, {}, eventId, {}, L"duplicate" } };
        if (!FindTarget(endpointId)) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"endpoint_changed" } };
        return { { V2Action::Kind::RequestWake, {}, eventId } };
    }

    std::vector<V2Action> V2StateMachine::OnHandoverRequest(int64_t, std::wstring const& endpointId, std::wstring const& eventId, bool authenticated, std::wstring const& intent)
    {
        if (!authenticated) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"authentication_failed" } };
        if (Seen(L"handover_request", endpointId, eventId)) return { { V2Action::Kind::IgnoreMessage, {}, eventId, {}, L"duplicate" } };
        if (!FindTarget(endpointId)) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"endpoint_changed" } };
        if (intent != L"manual") return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"invalid_intent" } };
        CancelTimers();
        activeEventId_ = eventId; lockedTargetEndpointId_ = endpointId; incomingIntent_ = intent;
        readyDirection_ = ReadyDirection::Inbound;
        state_ = V2CoordinatorState::AwaitingReady;
        return { { V2Action::Kind::RequestWake, {}, eventId } };
    }

    std::vector<V2Action> V2StateMachine::OnTargetReady(int64_t nowMs, std::wstring const& endpointId, std::wstring const& eventId, bool authenticated, bool)
    {
        if (!authenticated) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"authentication_failed" } };
        if (state_ != V2CoordinatorState::AwaitingReady || readyDirection_ == ReadyDirection::Inbound ||
            !Equal(activeEventId_, eventId) || !Equal(lockedTargetEndpointId_, endpointId))
            return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"no_pending_event" } };
        if (EventExpired(nowMs)) return Clear(L"peer_unavailable", V2CoordinatorState::Cancelled);
        CancelTimers(); state_ = V2CoordinatorState::Switching;
        return { { V2Action::Kind::RequestSwitch, {}, eventId, endpointId } };
    }

    std::vector<V2Action> V2StateMachine::OnCommitted(int64_t, std::wstring const& endpointId, std::wstring const& eventId, bool authenticated, bool)
    {
        if (!authenticated) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"authentication_failed" } };
        if (readyDirection_ == ReadyDirection::Outbound)
            return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"no_pending_event" } };
        if (Seen(L"committed", endpointId, eventId)) return { { V2Action::Kind::IgnoreMessage, {}, eventId, {}, L"duplicate" } };
        if (!Equal(activeEventId_, eventId) || !Equal(lockedTargetEndpointId_, endpointId))
            return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"no_pending_event" } };
        return Clear({}, V2CoordinatorState::Completed);
    }

    std::vector<V2Action> V2StateMachine::OnCancelled(int64_t, std::wstring const& endpointId, std::wstring const& eventId, bool authenticated, std::wstring const& reason)
    {
        if (!authenticated) return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"authentication_failed" } };
        if (!Equal(activeEventId_, eventId) || !Equal(lockedTargetEndpointId_, endpointId))
            return { { V2Action::Kind::IgnoreMessage, {}, eventId, endpointId, L"no_pending_event" } };
        return Clear(reason, V2CoordinatorState::Cancelled);
    }

    void V2StateMachine::SetTargetReachable(std::wstring const& endpointId, bool reachable)
    {
        auto found = std::find_if(enabledTargets_.begin(), enabledTargets_.end(), [&](auto const& target) { return Equal(target.endpointId, endpointId); });
        if (found != enabledTargets_.end()) found->reachable = reachable;
    }

    std::vector<V2Action> V2StateMachine::OnWakeCompleted(int64_t, std::wstring const& eventId, bool success)
    {
        if (!Equal(activeEventId_, eventId) || state_ != V2CoordinatorState::AwaitingReady ||
            readyDirection_ == ReadyDirection::Outbound) return {};
        state_ = V2CoordinatorState::AwaitingCommit;
        return { { V2Action::Kind::SendMessage, L"target_ready", activeEventId_, lockedTargetEndpointId_, {}, {}, success } };
    }

    std::vector<V2Action> V2StateMachine::OnSwitchCompleted(int64_t, std::wstring const& eventId, bool success)
    {
        if (state_ != V2CoordinatorState::Switching || !Equal(activeEventId_, eventId)) return {};
        auto endpoint = lockedTargetEndpointId_;
        auto actions = std::vector<V2Action>{ { V2Action::Kind::SendMessage, L"committed", eventId, endpoint, {}, {}, {}, success } };
        Append(actions, Clear({}, V2CoordinatorState::Completed)); return actions;
    }

    std::vector<V2Action> V2StateMachine::OnConfigurationChanged(int64_t)
    {
        if (activeEventId_.empty() && state_ == V2CoordinatorState::Idle) return {};
        return Clear(L"configuration_changed", V2CoordinatorState::Cancelled);
    }

    std::vector<V2Action> V2StateMachine::UpdatePeerRoutesAfterAuthenticatedCacheChange(
        std::wstring const& replacedEndpointId, bool coordinationEnabled,
        std::vector<V2Target> enabledTargets)
    {
        coordinationEnabled_ = coordinationEnabled;
        enabledTargets_ = std::move(enabledTargets);
        if (activeEventId_.empty()) return {};
        auto target = FindTarget(lockedTargetEndpointId_);
        if (coordinationEnabled_ && target && target->protocolVersion == 2 &&
            (replacedEndpointId.empty() || !Equal(lockedTargetEndpointId_, replacedEndpointId))) return {};
        return Clear(L"configuration_changed", V2CoordinatorState::Cancelled);
    }

    std::vector<V2Action> V2StateMachine::Advance(int64_t nowMs, bool includeExactDue)
    {
        auto dueAt = [&](int64_t value) { return nowMs > value || (includeExactDue && nowMs == value); };
        auto due = [&](std::optional<int64_t> value) { return value && dueAt(*value); };
        if (state_ != V2CoordinatorState::AwaitingReady || readyDirection_ == ReadyDirection::Inbound ||
            activeEventId_.empty()) return {};
        if (EventExpired(nowMs)) return Clear(L"peer_unavailable", V2CoordinatorState::Cancelled);
        if (due(fallbackDueMs_))
        {
            retryDueMs_.reset(); fallbackDueMs_.reset();
            auto target = FindTarget(lockedTargetEndpointId_);
            if (!coordinationEnabled_ || !target || target->protocolVersion != 2 || !target->reachable)
                return Clear(L"peer_unavailable", V2CoordinatorState::Cancelled);
            state_ = V2CoordinatorState::Switching;
            return { { V2Action::Kind::RequestSwitch, {}, activeEventId_, lockedTargetEndpointId_ } };
        }
        if (fallbackDueMs_ && nowMs >= *fallbackDueMs_) return {};
        if (!due(retryDueMs_) || requestCount_ >= MaximumRequests || !eventStartedMs_) return {};

        std::vector<V2Action> actions{
            { V2Action::Kind::SendMessage, L"handover_request", activeEventId_, lockedTargetEndpointId_, {}, L"manual" }
        };
        ++requestCount_; ++nextRetryOrdinal_;
        while (nextRetryOrdinal_ < MaximumRequests &&
            dueAt(*eventStartedMs_ + nextRetryOrdinal_ * RetryMilliseconds)) ++nextRetryOrdinal_;
        if (requestCount_ < MaximumRequests && nextRetryOrdinal_ < MaximumRequests)
            retryDueMs_ = *eventStartedMs_ + nextRetryOrdinal_ * RetryMilliseconds;
        else retryDueMs_.reset();
        return actions;
    }

    std::wstring V2StateName(V2CoordinatorState state)
    {
        switch (state)
        {
        case V2CoordinatorState::Idle: return L"idle";
        case V2CoordinatorState::AwaitingReady: return L"awaiting_ready"; case V2CoordinatorState::AwaitingCommit: return L"awaiting_commit";
        case V2CoordinatorState::Switching: return L"switching"; case V2CoordinatorState::Completed: return L"completed";
        case V2CoordinatorState::Cancelled: return L"cancelled";
        }
        return L"idle";
    }
}
