#include "Localization.h"
#pragma once
#include "DisplayModel.h"
#include <map>

namespace DisplaySwitcher::Native
{
    inline constexpr int CurrentAppConfigSchemaVersion = 5;

    enum class AppConfigSaveFaultForTesting
    {
        None,
        TemporaryWrite,
        ReadbackMismatch,
        AtomicReplace,
    };

    class RuntimeSafetyGate final
    {
    public:
        explicit RuntimeSafetyGate(bool blocked = false) noexcept : blocked_(blocked) {}
        void Block() noexcept { blocked_.store(true, std::memory_order_release); }
        void Allow() noexcept { blocked_.store(false, std::memory_order_release); }
        bool AllowsSideEffects() const noexcept { return !blocked_.load(std::memory_order_acquire); }

    private:
        std::atomic<bool> blocked_{};
    };

    enum class PeerRouteCacheUpdate { Invalid, Unchanged, Changed };

    struct AppConfig;

    struct ManualSwitchRequestDecision
    {
        bool switchSelectedProfile{};
        std::wstring profileId;
    };

    struct ManualSwitchSendToken
    {
        uint64_t generation{};
        std::wstring eventId;
        bool terminal{};
        explicit operator bool() const noexcept { return generation != 0; }
    };

    class ManualSwitchSendGate final
    {
    public:
        void Begin(std::wstring const& eventId, std::wstring const& endpointId, bool inbound = false);
        ManualSwitchSendToken Authorize(std::wstring const& eventId, bool terminal);
        bool IsValid(ManualSwitchSendToken const& token) const;
        std::optional<int> WithValidToken(ManualSwitchSendToken const& token,
            std::function<int()> const& operation);
        void Finish(ManualSwitchSendToken const& token);
        void CancelRegular(std::wstring const& eventId);
        void Reset();

    private:
        mutable std::mutex mutex_;
        uint64_t nextGeneration_{};
        uint64_t regularGeneration_{};
        std::wstring regularEventId_;
        std::wstring regularEndpointId_;
        struct TerminalRoute
        {
            std::wstring eventId;
            std::wstring endpointId;
        };
        std::map<uint64_t, TerminalRoute> terminalGenerations_;
    };

    class ManualSwitchProfileBinding final
    {
    public:
        bool Bind(AppConfig const& config, std::wstring const& profileId,
            std::wstring const& eventId);
        CollaborationProfile const* Resolve(AppConfig const& config,
            std::wstring const& eventId, std::wstring const& endpointId) const;
        ManualSwitchRequestDecision DecideRequestSwitch(AppConfig const& config,
            std::wstring const& eventId, std::wstring const& endpointId) const;
        bool ShouldCancelBeforePublishing(AppConfig const& candidate) const;
        bool MatchesEvent(std::wstring const& eventId) const noexcept;
        std::wstring const& EventId() const noexcept { return eventId_; }
        std::wstring const& EndpointId() const noexcept { return endpointId_; }
        void Clear() noexcept;

    private:
        std::wstring profileId_;
        std::wstring eventId_;
        std::wstring endpointId_;
    };

    struct AppConfig
    {
        UsbSwitchConfig usbSwitch;

        bool linkAllDisplays{ false };
        std::vector<DisplayConfig> displays;
        std::wstring localEndpointId;
        std::wstring localDeviceName{ ::DisplaySwitcher::Native::UiText(L"本机") };
        int listenPort{ 49731 };
        std::vector<CollaborationProfile> collaborationProfiles;
        bool startWithWindows{ false };
        bool detailedDiagnosticRecording{ false };
        bool displayConfigurationSafeMode{ false };

        bool HasUsbDeviceConfiguration() const noexcept;
        bool HasDisplayConfiguration(std::wstring const& profileId = {}) const noexcept;
        bool HasCollaborationProfile(std::wstring const& profileId) const noexcept;
        CollaborationProfile const* FindCollaborationProfile(std::wstring const& profileId) const noexcept;
        CollaborationProfile* FindCollaborationProfile(std::wstring const& profileId) noexcept;
        std::vector<CollaborationProfile> ReadonlyEnabledProfiles() const;
        std::vector<CollaborationProfile> EnabledCompleteProfiles() const;
        bool CanCoordinateWithProfile(std::wstring const& profileId) const;
        bool CanContinueProfileSend(CollaborationProfile const& captured,
            std::wstring const& endpointId) const;
        PeerRouteCacheUpdate UpdateAuthenticatedPeerRoute(std::wstring const& profileId,
            std::wstring const& endpointId);
        std::vector<CollaborationProfile> UnboundBootstrapProfiles() const;
        std::vector<CollaborationProfile> EnabledStatusProbeProfiles() const;
        std::optional<int> V2ListenerPort() const;
        std::vector<std::wstring> OrderedDisplayIds() const;
        bool HasValidProfileDisplayMapping(std::wstring const& profileId) const noexcept;
        int PeerInputForDisplay(std::wstring const& profileId, std::wstring const& displayId, int fallback = -1) const noexcept;
        std::optional<int> UsbInputForDisplay(std::wstring const& displayId) const noexcept;
        ProfileInspectionResult InspectProfile(std::wstring const& profileId,
            std::wstring const& observedEndpointId = {}, std::optional<int> observedProtocolVersion = std::nullopt) const;
        ProfileDisplaySelection SelectProfileDisplays(std::wstring const& profileId) const;
        static bool IsValidPairingCode(std::wstring const& code, bool requireNormalized = false);
        static std::wstring NormalizeNfc(std::wstring const& text);
        static bool IsValidConfigurationPath(std::wstring const& path) noexcept;
        static AppConfig Load(bool* firstRun = nullptr);
        static AppConfig LoadFromPath(std::filesystem::path const& path, bool* firstRun = nullptr,
            AppConfigSaveFaultForTesting migrationFault = AppConfigSaveFaultForTesting::None);
        void EnterSafeState() noexcept;
        void Save() const;
        void SaveToPath(std::filesystem::path const& path,
            AppConfigSaveFaultForTesting fault = AppConfigSaveFaultForTesting::None) const;
        static std::filesystem::path ConfigPath();
    };
}
