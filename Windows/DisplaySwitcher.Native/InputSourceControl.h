#pragma once

#include "DdcControl.h"
#include "V2StateMachine.h"

namespace DisplaySwitcher::Native
{
    // Binding transitions belong to the controller thread. Workers only keep a
    // cancellation token or use the thread-safe send gate.
    class ManualSwitchLifetime final
    {
    public:
        bool Begin(AppConfig const& config, std::wstring const& profileId, std::wstring const& eventId);
        void RevokeWrites() noexcept { cancellation_.Cancel(); }
        void Retire();
        void RetireUnless(std::wstring const& activeEventId);
        void ObserveInboundHandover(std::vector<V2Action> const& actions, std::wstring const& sourceEndpointId);
        std::vector<V2Action> CompleteWake(V2StateMachine& machine, DdcCancellationToken const& token,
            int64_t nowMs, std::wstring const& eventId, bool success) const;
        std::vector<V2Action> CompleteSwitch(V2StateMachine& machine, DdcCancellationToken const& token,
            int64_t nowMs, std::wstring const& eventId, bool success) const;
        void Pause(V2StateMachine* machine, int64_t nowMs);
        void Reset();
        ManualSwitchProfileBinding const& Binding() const noexcept { return binding_; }
        ManualSwitchSendGate& SendGate() noexcept { return sendGate_; }
        DdcCancellationToken Token() const noexcept { return token_; }

    private:
        ManualSwitchProfileBinding binding_;
        std::wstring sendEventId_;
        ManualSwitchSendGate sendGate_;
        DdcCancellationSource cancellation_;
        DdcCancellationToken token_;
    };

    // Call after taking the native serialization lock and resolving the handle.
    // The atomic token check admits exactly this call; revocation never waits
    // for or rolls back an admitted driver call.
    template<typename Write>
    std::optional<bool> TryStartInputSourceWrite(DdcCancellationToken const& cancellation, Write&& write)
    {
        if (cancellation.IsCanceled()) return std::nullopt;
        return write();
    }

    struct InputSourceWriteResult
    {
        bool success{};
        DdcErrorKind error{ DdcErrorKind::None };
        std::wstring message;
        uint64_t topologyGeneration{};
    };

    class IInputSourceTransport
    {
    public:
        virtual ~IInputSourceTransport() = default;
        virtual DdcBackendStatus Status() const = 0;
        virtual InputSourceWriteResult WriteInputSource(std::wstring const& monitorId, int value,
            DdcCancellationToken const& cancellation) = 0;
        virtual uint64_t TopologyGeneration() const noexcept = 0;
        virtual DisplayTopologyTrust TopologyTrust() const noexcept = 0;
        virtual void InvalidateTopology() noexcept = 0;
    };

    using DisplayActionObserver = std::function<void(DisplayConfig const&, bool, DdcErrorKind)>;

    struct InputSourceActionPlan
    {
        AppConfig config;
        bool topologyTrusted{};
        std::wstring error;
    };

    InputSourceActionPlan PrepareInputSourceActionPlan(AppConfig const& config,
        DdcEnumerationResult const& enumeration);

    InputSourceWriteResult WriteInputSourceWithOneRefresh(IInputSourceTransport& transport,
        std::wstring const& monitorId, int value, DdcCancellationToken const& cancellation);

    class InputSourceSwitchService final
    {
    public:
        explicit InputSourceSwitchService(IInputSourceTransport* transport,
            std::function<bool()> sideEffectsAllowed = {});
        ActionResult SwitchDisplaysToMac(AppConfig const& config, DdcCancellationToken const& cancellation,
            DisplayActionObserver observer = {}) const;

    private:
        bool Allowed(AppConfig const& config, DdcCancellationToken const& cancellation) const;

        IInputSourceTransport* transport_{};
        std::function<bool()> sideEffectsAllowed_;
    };

    ActionResult SwitchDisplaysToMac(AppConfig const& config, IInputSourceTransport* transport,
        DisplayActionObserver observer = {});
}
