#pragma once

#include <cstdint>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "DisplayModel.h"

namespace DisplaySwitcher::Native
{
    enum class ProfileDetectionOutcome
    {
        Pending,
        V2Available,
        AuthenticationFailed,
        NoResponse,
        NetworkNotReady,
        SendFailed,
        RouteSaveFailed,
        LocalConfigurationIncomplete,
    };

    struct ProfileDetectionResult
    {
        ProfileDetectionOutcome outcome{ ProfileDetectionOutcome::Pending };
        std::wstring observedEndpointId;
        bool endpointConfirmationRequired{};
        bool endpointChanged{};
    };

    struct ProfileDetectionAction
    {
        enum class Kind { None, SendV2Probe, Complete };
        Kind kind{ Kind::None };
        std::wstring eventId;
        ProfileDetectionResult result;
    };

    bool ApplyProfileDetectionResult(CollaborationProfile& profile,
        ProfileDetectionResult const& result, bool endpointConfirmed);

    struct StatusProbeErrorGeneration
    {
        uint64_t configuration{};
        uint64_t sideEffects{};
        uint64_t detection{};

        bool operator==(StatusProbeErrorGeneration const&) const = default;
    };

    // UI-thread ordering shared by periodic probes and authoritative connection feedback.
    class StatusProbeErrorOrder final
    {
    public:
        uint64_t BeginProbe() noexcept { return ++sequence_; }
        void ConnectionStatusChanged() noexcept { latestPresentation_ = ++sequence_; }
        bool TryPresentError(uint64_t probeSequence) noexcept
        {
            if (probeSequence <= latestPresentation_) return false;
            latestPresentation_ = probeSequence;
            return true;
        }

    private:
        uint64_t sequence_{};
        uint64_t latestPresentation_{};
    };

    class PendingStatusProbe final
    {
    public:
        void Begin(std::wstring eventId, int64_t expiresAtMilliseconds);
        bool BeginIfNeeded(std::wstring eventId, int64_t nowMilliseconds, int64_t timeoutMilliseconds);
        bool Matches(std::wstring const& eventId, int64_t nowMilliseconds) const;
        bool MatchesAndConsume(std::wstring const& eventId, int64_t nowMilliseconds);
        bool TryConsumeSendError(std::wstring const& eventId, int64_t nowMilliseconds,
            StatusProbeErrorGeneration const& sent, StatusProbeErrorGeneration const& current,
            bool disposed, bool detectionActive, bool sideEffectsAllowed,
            StatusProbeErrorOrder& order, uint64_t probeSequence);
        bool Expired(int64_t nowMilliseconds) const noexcept;
        bool Active() const noexcept { return !eventId_.empty(); }
        void Clear() noexcept { eventId_.clear(); expiresAtMilliseconds_ = 0; }

    private:
        std::wstring eventId_;
        int64_t expiresAtMilliseconds_{};
    };

    class ProfileDetectionSession final
    {
    public:
        static constexpr int64_t ProbeTimeoutMilliseconds = 2000;

        ProfileDetectionAction Start(int64_t nowMilliseconds, bool localConfigurationComplete,
            std::wstring const& savedEndpointId, std::wstring v2EventId);
        ProfileDetectionAction Advance(int64_t nowMilliseconds);
        void MarkProbeSent(int64_t nowMilliseconds) noexcept;
        ProfileDetectionAction OnV2StatusResponse(int64_t nowMilliseconds, std::wstring const& eventId,
            std::wstring const& sourceEndpointId, bool authenticated);
        void Cancel() noexcept;
        bool Active() const noexcept { return active_; }
        bool WaitingForV2() const noexcept { return active_ && phase_ == Phase::V2; }
        std::wstring const& PendingEventId() const noexcept { return pendingEventId_; }

    private:
        enum class Phase { None, V2 };
        ProfileDetectionAction Complete(ProfileDetectionResult result);

        bool active_{};
        Phase phase_{ Phase::None };
        int64_t deadlineMilliseconds_{};
        std::wstring pendingEventId_;
        std::wstring savedEndpointId_;
    };

    class ProfileDetectionAsyncOperation final
    {
    public:
        using IsCanceled = std::function<bool()>;
        using Work = std::function<bool(IsCanceled const&)>;
        using Dispatch = std::function<void(std::function<void()>)>;
        using Completion = std::function<void(bool)>;

        ProfileDetectionAsyncOperation();
        ~ProfileDetectionAsyncOperation();
        void Start(Work work, Dispatch dispatch, Completion completion);
        void Cancel() noexcept;

    private:
        struct State { std::atomic<uint64_t> generation{}; };
        std::shared_ptr<State> state_;
    };
}
