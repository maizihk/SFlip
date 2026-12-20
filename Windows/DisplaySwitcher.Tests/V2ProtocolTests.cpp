#include "../DisplaySwitcher.Native/pch.h"
#include "../DisplaySwitcher.Native/V2Protocol.h"
#include "../DisplaySwitcher.Native/V2StateMachine.h"
#include "../DisplaySwitcher.Native/UsbSwitchCoordinator.h"

#include <iostream>

using namespace DisplaySwitcher::Native;
using namespace winrt;
using namespace Windows::Data::Json;

namespace
{
    std::filesystem::path FindRepositoryRoot()
    {
        auto path = std::filesystem::current_path();
        for (int index = 0; index < 10; ++index)
        {
            if (std::filesystem::exists(path / L"contracts/protocol-v2/state-machine-vectors.json")) return path;
            if (!path.has_parent_path()) break;
            path = path.parent_path();
        }
        throw std::runtime_error("repository root not found");
    }

    JsonObject ReadJson(std::filesystem::path const& path)
    {
        std::ifstream stream(path, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        return JsonObject::Parse(to_hstring(bytes));
    }

    std::wstring String(JsonObject const& object, wchar_t const* name)
    {
        if (!object.HasKey(name) || object.GetNamedValue(name).ValueType() == JsonValueType::Null) return {};
        return object.GetNamedString(name).c_str();
    }

    bool Bool(JsonObject const& object, wchar_t const* name, bool fallback = false)
    {
        return object.HasKey(name) ? object.GetNamedBoolean(name) : fallback;
    }

    std::vector<uint8_t> Hex(std::wstring const& value)
    {
        if (value.size() % 2) throw std::runtime_error("invalid hex");
        std::vector<uint8_t> result;
        for (size_t index = 0; index < value.size(); index += 2)
        {
            auto digit = [](wchar_t c) -> uint8_t
            {
                if (c >= L'0' && c <= L'9') return static_cast<uint8_t>(c - L'0');
                if (c >= L'a' && c <= L'f') return static_cast<uint8_t>(c - L'a' + 10);
                if (c >= L'A' && c <= L'F') return static_cast<uint8_t>(c - L'A' + 10);
                throw std::runtime_error("invalid hex");
            };
            result.push_back(static_cast<uint8_t>((digit(value[index]) << 4) | digit(value[index + 1])));
        }
        return result;
    }

    std::wstring Utf8(std::vector<uint8_t> const& bytes)
    {
        return to_hstring(std::string(reinterpret_cast<char const*>(bytes.data()), bytes.size())).c_str();
    }

    V2Message Message(JsonObject const& object)
    {
        V2Message result;
        result.version = static_cast<int>(object.GetNamedNumber(L"version"));
        result.type = String(object, L"type"); result.eventId = String(object, L"eventID");
        result.sourceEndpointId = String(object, L"sourceEndpointID");
        if (object.HasKey(L"targetEndpointID") && object.GetNamedValue(L"targetEndpointID").ValueType() != JsonValueType::Null)
            result.targetEndpointId = String(object, L"targetEndpointID");
        result.sourcePlatform = String(object, L"sourcePlatform");
        result.timestamp = static_cast<int64_t>(object.GetNamedNumber(L"timestamp")); result.nonce = String(object, L"nonce");
        if (object.HasKey(L"intent")) result.intent = String(object, L"intent");
        if (object.HasKey(L"wakeSucceeded")) result.wakeSucceeded = Bool(object, L"wakeSucceeded");
        if (object.HasKey(L"switchSucceeded")) result.switchSucceeded = Bool(object, L"switchSucceeded");
        if (object.HasKey(L"reason")) result.reason = String(object, L"reason");
        return result;
    }

    V2CoordinatorState State(std::wstring const& value)
    {
        if (value == L"idle") return V2CoordinatorState::Idle;
        if (value == L"awaiting_ready") return V2CoordinatorState::AwaitingReady;
        if (value == L"awaiting_commit") return V2CoordinatorState::AwaitingCommit;
        if (value == L"switching") return V2CoordinatorState::Switching;
        if (value == L"completed") return V2CoordinatorState::Completed;
        if (value == L"cancelled") return V2CoordinatorState::Cancelled;
        throw std::runtime_error("unknown v2 state");
    }

    std::wstring Kind(V2Action::Kind kind)
    {
        switch (kind)
        {
        case V2Action::Kind::SendMessage: return L"sendMessage";
        case V2Action::Kind::RequestWake: return L"requestWake";
        case V2Action::Kind::RequestSwitch: return L"requestSwitch";
        case V2Action::Kind::LockTarget: return L"lockTarget";
        case V2Action::Kind::PromptManualSelection: return L"promptManualSelection";
        case V2Action::Kind::IgnoreMessage: return L"ignoreMessage";
        case V2Action::Kind::ClearEvent: return L"clearEvent";
        case V2Action::Kind::SetPeerReachable: return L"setPeerReachable";
        }
        return {};
    }

    struct TimedAction { int64_t atMs{}; V2Action action; };

    void Append(std::vector<TimedAction>& output, int64_t atMs, std::vector<V2Action> actions)
    {
        for (auto& action : actions) output.push_back({ atMs, std::move(action) });
    }

    std::vector<V2Action> Apply(V2StateMachine& machine, int64_t atMs, JsonObject const& input)
    {
        auto kind = String(input, L"kind");
        auto endpoint = String(input, L"endpointID");
        auto event = String(input, L"eventID");
        auto authenticated = Bool(input, L"authenticated");
        if (kind == L"advanceTime") return {};
        if (kind == L"statusProbe") return machine.OnStatusProbe(atMs, endpoint, event, authenticated);
        if (kind == L"manualSelect") return machine.OnManualSelect(atMs, endpoint, event);
        if (kind == L"receiveWakeDisplay") return machine.OnWakeDisplay(atMs, endpoint, event, authenticated);
        if (kind == L"receiveHandoverRequest") return machine.OnHandoverRequest(atMs, endpoint, event, authenticated, String(input, L"intent"));
        if (kind == L"receiveTargetReady") return machine.OnTargetReady(atMs, endpoint, event, authenticated, Bool(input, L"wakeSucceeded"));
        if (kind == L"receiveCommitted") return machine.OnCommitted(atMs, endpoint, event, authenticated, Bool(input, L"switchSucceeded"));
        if (kind == L"wakeCompleted") return machine.OnWakeCompleted(atMs, event, Bool(input, L"success"));
        if (kind == L"switchCompleted") return machine.OnSwitchCompleted(atMs, event, Bool(input, L"success"));
        if (kind == L"configurationChanged") return machine.OnConfigurationChanged(atMs);
        throw std::runtime_error("unknown v2 input kind");
    }

    bool Matches(TimedAction const& actual, JsonObject const& expected)
    {
        if (actual.atMs != static_cast<int64_t>(expected.GetNamedNumber(L"atMs")) || Kind(actual.action.kind) != String(expected, L"kind")) return false;
        if (expected.HasKey(L"type") && actual.action.type != String(expected, L"type")) return false;
        if (expected.HasKey(L"eventID") && actual.action.eventId != String(expected, L"eventID")) return false;
        if (expected.HasKey(L"endpointID") && actual.action.endpointId != String(expected, L"endpointID")) return false;
        if (expected.HasKey(L"reason") && actual.action.reason != String(expected, L"reason")) return false;
        if (expected.HasKey(L"intent") && actual.action.intent != String(expected, L"intent")) return false;
        if (expected.HasKey(L"wakeSucceeded") && actual.action.wakeSucceeded != std::optional<bool>(Bool(expected, L"wakeSucceeded"))) return false;
        if (expected.HasKey(L"switchSucceeded") && actual.action.switchSucceeded != std::optional<bool>(Bool(expected, L"switchSucceeded"))) return false;
        if (expected.HasKey(L"value") && actual.action.value != Bool(expected, L"value")) return false;
        return true;
    }
}

int RunV2ProtocolVectorTests()
{
    auto root = FindRepositoryRoot();
    int failures{};
    auto fail = [&](std::wstring const& id, std::wstring const& detail)
    {
        ++failures; std::wcerr << L"FAIL " << id << L": " << detail << L'\n';
    };

    auto auth = ReadJson(root / L"contracts/protocol-v2/auth-vectors.json");
    for (auto const& item : auth.GetNamedArray(L"normalizationVectors"))
    {
        auto vector = item.GetObjectW(); auto id = String(vector, L"id");
        auto actual = NormalizeV2PairingSecret(Utf8(Hex(String(vector, L"inputUtf8Hex"))));
        if (actual != Hex(String(vector, L"expectedNfcUtf8Hex"))) fail(id, L"NFC bytes differ");
    }
    auto secret = Hex(String(auth, L"syntheticInputSecretHex"));
    for (auto const& item : auth.GetNamedArray(L"vectors"))
    {
        auto vector = item.GetObjectW(); auto id = String(vector, L"id");
        auto key = DeriveV2AuthenticationKey(secret, String(vector, L"sourceEndpointID"));
        if (Base64UrlEncode(key) != String(vector, L"expectedDerivedKeyBase64Url")) fail(id, L"derived key differs");
        if (vector.HasKey(L"messageWithoutAuthTag"))
        {
            auto message = Message(vector.GetNamedObject(L"messageWithoutAuthTag"));
            auto canonical = CanonicalV2AuthenticationInput(message);
            std::vector<uint8_t> bytes(canonical.begin(), canonical.end());
            if (bytes != Hex(String(vector, L"expectedCanonicalUtf8Hex"))) fail(id, L"canonical input differs");
            if (ComputeV2AuthenticationTag(key, message) != String(vector, L"expectedAuthTag")) fail(id, L"authentication tag differs");
        }
    }

    auto messages = ReadJson(root / L"contracts/protocol-v2/message-validation-vectors.json");
    auto messageKey = Base64UrlDecode(String(messages, L"authKeyBase64Url"));
    int messageCount{};
    for (auto const& item : messages.GetNamedArray(L"vectors"))
    {
        ++messageCount; auto vector = item.GetObjectW(); auto id = String(vector, L"id"); auto input = vector.GetNamedObject(L"input");
        auto json = String(input, L"encoding") == L"rawUtf8" ? to_string(String(input, L"value")) : to_string(input.GetNamedObject(L"value").Stringify());
        V2Message message; auto result = ParseV2Message(json, message);
        if (result.accepted)
            result = ValidateV2Message(message, String(messages, L"localEndpointID"), String(messages, L"knownSourceEndpointID"),
                messageKey, static_cast<int64_t>(messages.GetNamedNumber(L"referenceTime")));
        auto expected = vector.GetNamedObject(L"expected");
        if (result.accepted != Bool(expected, L"accepted") || result.reason != String(expected, L"reason"))
            fail(id, L"validation result differs: " + result.reason);
    }
    {
        auto source = messages.GetNamedArray(L"vectors").GetAt(1).GetObjectW().GetNamedObject(L"input").GetNamedObject(L"value");
        V2Message replayed; auto parsed = ParseV2Message(to_string(source.Stringify()), replayed); V2ReplayCache replay;
        auto first = parsed.accepted ? ValidateV2Message(replayed, String(messages, L"localEndpointID"), String(messages, L"knownSourceEndpointID"),
            messageKey, static_cast<int64_t>(messages.GetNamedNumber(L"referenceTime")), &replay, 1000) : parsed;
        auto duplicate = ValidateV2Message(replayed, String(messages, L"localEndpointID"), String(messages, L"knownSourceEndpointID"),
            messageKey, static_cast<int64_t>(messages.GetNamedNumber(L"referenceTime")), &replay, 2000);
        auto reused = replayed; reused.eventId = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
        reused.authTag = ComputeV2AuthenticationTag(messageKey, reused);
        auto collision = ValidateV2Message(reused, String(messages, L"localEndpointID"), String(messages, L"knownSourceEndpointID"),
            messageKey, static_cast<int64_t>(messages.GetNamedNumber(L"referenceTime")), &replay, 3000);
        if (!first.accepted || !duplicate.accepted || !duplicate.duplicate || collision.accepted || collision.reason != L"nonce_reuse")
            fail(L"REPLAY-001", L"duplicate/reused nonce policy differs");
        auto serialized = SerializeV2Message(replayed);
        if (serialized.find("pairingCode") != std::string::npos || serialized.find("usb") != std::string::npos || serialized.find("displayID") != std::string::npos)
            fail(L"PRIVACY-001", L"v2 datagram contains local device data");
        if (!IsV2Datagram(serialized) || IsV2Datagram(R"({"version":1})")
            || IsV2Datagram(R"({"version":"2"})") || IsV2Datagram(R"({"version":3})"))
            fail(L"DISPATCH-001", L"v2-only version dispatcher differs");
    }

    auto states = ReadJson(root / L"contracts/protocol-v2/state-machine-vectors.json");
    int stateCount{};
    for (auto const& item : states.GetNamedArray(L"vectors"))
    {
        ++stateCount; auto vector = item.GetObjectW(); auto id = String(vector, L"id"); auto initialJson = vector.GetNamedObject(L"initialState");
        V2StateInitial initial{ String(initialJson, L"localEndpointID"), Bool(initialJson, L"coordinationEnabled"), State(String(initialJson, L"state")),
            String(initialJson, L"activeEventID"), String(initialJson, L"lockedTargetEndpointID") };
        for (auto const& targetValue : initialJson.GetNamedArray(L"enabledTargets"))
        {
            auto target = targetValue.GetObjectW();
            initial.enabledTargets.push_back({ String(target, L"endpointID"), 2, Bool(target, L"reachable") });
        }
        V2StateMachine machine(std::move(initial)); std::vector<TimedAction> actual; int64_t cursor = -1;
        for (auto const& stepValue : vector.GetNamedArray(L"steps"))
        {
            auto step = stepValue.GetObjectW(); auto atMs = static_cast<int64_t>(step.GetNamedNumber(L"atMs"));
            for (auto tick = cursor + 1; tick < atMs; ++tick) Append(actual, tick, machine.Advance(tick));
            Append(actual, atMs, Apply(machine, atMs, step.GetNamedObject(L"input")));
            Append(actual, atMs, machine.Advance(atMs)); cursor = atMs;
        }
        auto expectedActions = vector.GetNamedArray(L"expectedActions");
        if (actual.size() != expectedActions.Size()) fail(id, L"action count differs");
        else for (uint32_t index = 0; index < expectedActions.Size(); ++index)
            if (!Matches(actual[index], expectedActions.GetAt(index).GetObjectW())) { fail(id, L"action differs at index " + std::to_wstring(index)); break; }
        auto finalJson = vector.GetNamedObject(L"finalState"); auto snapshot = machine.Snapshot();
        if (snapshot.state != State(String(finalJson, L"state")) || snapshot.activeEventId != String(finalJson, L"activeEventID") ||
            snapshot.lockedTargetEndpointId != String(finalJson, L"lockedTargetEndpointID")) fail(id, L"final state differs");
        int wake{}, switches{};
        for (auto const& timed : actual) { if (timed.action.kind == V2Action::Kind::RequestWake) ++wake; if (timed.action.kind == V2Action::Kind::RequestSwitch) ++switches; }
        auto hardware = vector.GetNamedObject(L"expectedHardwareCalls");
        if (wake != static_cast<int>(hardware.GetNamedNumber(L"wake")) || switches != static_cast<int>(hardware.GetNamedNumber(L"switchDisplay")) ||
            hardware.GetNamedNumber(L"inputActions") != 0) fail(id, L"hardware call count differs");
    }
    {
        auto const peer = L"22222222-2222-4222-8222-222222222222";
        auto const incoming = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
        V2StateMachine machine({ L"11111111-1111-4111-8111-111111111111", true,
            V2CoordinatorState::Idle, {}, {}, { { peer, 2, true } } });
        machine.OnManualSelect(0, peer, L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa");
        auto received = machine.OnHandoverRequest(100, peer, incoming, true, L"manual");
        if (received.size() != 1 || received[0].kind != V2Action::Kind::RequestWake)
            fail(L"overlapping_requests", L"incoming event must request wake");
        for (auto now : { 150, 300, 450, 600, 1000 })
            if (!machine.Advance(now).empty())
                fail(L"overlapping_requests", L"old outgoing timers affected incoming event");
        auto ready = machine.OnWakeCompleted(1001, incoming, true);
        if (ready.size() != 1 || ready[0].type != L"target_ready"
            || machine.Snapshot().state != V2CoordinatorState::AwaitingCommit)
            fail(L"overlapping_requests", L"delayed wake must complete the incoming event");
        machine.OnCommitted(1002, peer, incoming, true, true);
        if (machine.Snapshot().state != V2CoordinatorState::Completed)
            fail(L"overlapping_requests", L"incoming event must still complete");
    }
    {
        auto const local = L"11111111-1111-4111-8111-111111111111";
        auto const peer = L"22222222-2222-4222-8222-222222222222";
        auto const firstEvent = L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
        auto const secondEvent = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
        auto makeMachine = [&]
        {
            return V2StateMachine({ local, true, V2CoordinatorState::Idle, {}, {}, { { peer, 2, true } } });
        };
        auto count = [](std::vector<V2Action> const& actions, V2Action::Kind kind)
        {
            return static_cast<int>(std::count_if(actions.begin(), actions.end(),
                [&](auto const& action) { return action.kind == kind; }));
        };

        auto regular = makeMachine();
        auto started = regular.OnManualSelect(0, peer, firstEvent);
        if (count(started, V2Action::Kind::SendMessage) != 1 || !regular.Advance(149).empty())
            fail(L"handover_deadline_regular", L"the initial request or pre-150 boundary differs");
        for (auto now : { 150, 300, 450 })
        {
            auto actions = regular.Advance(now);
            if (count(actions, V2Action::Kind::SendMessage) != 1)
                fail(L"handover_deadline_regular", L"a fixed retry slot did not send exactly once");
        }
        if (!regular.Advance(599).empty())
            fail(L"handover_deadline_regular", L"fallback ran before 600 ms");
        auto regularFallback = regular.Advance(600);
        if (count(regularFallback, V2Action::Kind::RequestSwitch) != 1 || !regular.Advance(601).empty())
            fail(L"handover_deadline_regular", L"fallback did not run exactly once at 600 ms");

        auto afterBoundary = makeMachine();
        afterBoundary.OnManualSelect(0, peer, firstEvent);
        if (count(afterBoundary.Advance(151), V2Action::Kind::SendMessage) != 1)
            fail(L"handover_deadline_151", L"a retry just after 150 ms was lost");

        auto delayed = makeMachine();
        delayed.OnManualSelect(0, peer, firstEvent);
        auto delayed250 = delayed.Advance(250);
        if (count(delayed250, V2Action::Kind::SendMessage) != 1 || !delayed.Advance(250).empty())
            fail(L"handover_deadline_delayed", L"a delayed tick concentrated retry sends");
        for (auto now : { 410, 575 })
            if (count(delayed.Advance(now), V2Action::Kind::SendMessage) != 1)
                fail(L"handover_deadline_delayed", L"an irregular tick did not send at most one retry");
        if (count(delayed.Advance(600), V2Action::Kind::RequestSwitch) != 1)
            fail(L"handover_deadline_delayed", L"execution drift moved the fixed 600 ms fallback");

        for (auto now : { 600, 601, 625 })
        {
            auto firstTickLate = makeMachine();
            firstTickLate.OnManualSelect(0, peer, firstEvent);
            auto actions = firstTickLate.Advance(now);
            if (actions.size() != 1 || actions[0].kind != V2Action::Kind::RequestSwitch)
                fail(L"handover_deadline_first_tick", L"the first tick at or after 600 ms replayed retries");
        }

        auto offline = makeMachine();
        offline.OnManualSelect(0, peer, firstEvent);
        offline.Advance(150); offline.Advance(300); offline.Advance(450);
        offline.SetTargetReachable(peer, false);
        auto offlineFallback = offline.Advance(600);
        if (count(offlineFallback, V2Action::Kind::RequestSwitch) != 0 ||
            offline.Snapshot().state != V2CoordinatorState::Cancelled)
            fail(L"handover_deadline_offline", L"an offline target received a late fallback switch");

        auto expired = makeMachine();
        expired.OnManualSelect(0, peer, firstEvent);
        auto expiredActions = expired.Advance(12000);
        if (count(expiredActions, V2Action::Kind::RequestSwitch) != 0 ||
            expired.Snapshot().state != V2CoordinatorState::Cancelled)
            fail(L"handover_deadline_expired", L"an event beyond the 10-second validity window switched late");
        auto expiredReady = makeMachine();
        expiredReady.OnManualSelect(0, peer, firstEvent);
        auto expiredReadyActions = expiredReady.OnTargetReady(12000, peer, firstEvent, true, true);
        if (count(expiredReadyActions, V2Action::Kind::RequestSwitch) != 0 ||
            expiredReady.Snapshot().state != V2CoordinatorState::Cancelled)
            fail(L"handover_deadline_expired_ready", L"a late ready bypassed the event validity check");

        auto exclusiveBoundary = makeMachine();
        exclusiveBoundary.OnManualSelect(0, peer, firstEvent);
        auto exactExclusive = exclusiveBoundary.Advance(600, false);
        auto afterExclusive = exclusiveBoundary.Advance(601, false);
        if (!exactExclusive.empty() || afterExclusive.size() != 1 ||
            afterExclusive[0].kind != V2Action::Kind::RequestSwitch)
            fail(L"handover_deadline_exclusive_boundary", L"exclusive 600 ms evaluation retried or lost the later fallback");

        auto readyFirst = makeMachine();
        readyFirst.OnManualSelect(0, peer, firstEvent);
        auto readyAction = readyFirst.OnTargetReady(600, peer, firstEvent, true, true);
        auto readyThenFallback = readyFirst.Advance(600);
        if (count(readyAction, V2Action::Kind::RequestSwitch) != 1 || !readyThenFallback.empty())
            fail(L"handover_deadline_ready_race", L"ready followed by fallback requested more than one switch");
        auto fallbackFirst = makeMachine();
        fallbackFirst.OnManualSelect(0, peer, firstEvent);
        auto fallbackAction = fallbackFirst.Advance(600);
        auto lateReady = fallbackFirst.OnTargetReady(600, peer, firstEvent, true, true);
        if (count(fallbackAction, V2Action::Kind::RequestSwitch) != 1 ||
            count(lateReady, V2Action::Kind::RequestSwitch) != 0)
            fail(L"handover_deadline_ready_race", L"fallback followed by ready requested more than one switch");

        auto completed = makeMachine();
        completed.OnManualSelect(0, peer, firstEvent);
        completed.Advance(600);
        auto committed = completed.OnSwitchCompleted(601, firstEvent, true);
        auto repeatedCompletion = completed.OnSwitchCompleted(602, firstEvent, true);
        auto confirmationAfterCompletion = completed.OnTargetReady(603, peer, firstEvent, true, true);
        if (count(committed, V2Action::Kind::SendMessage) != 1 || !repeatedCompletion.empty() ||
            count(confirmationAfterCompletion, V2Action::Kind::RequestSwitch) != 0)
            fail(L"handover_deadline_commit_once", L"completion emitted more than one logical committed or accepted late ready");

        auto configured = makeMachine();
        configured.OnManualSelect(0, peer, firstEvent);
        configured.OnConfigurationChanged(100);
        if (!configured.Advance(600).empty())
            fail(L"handover_deadline_configuration", L"configuration cancellation left a fallback active");
        auto targetChanged = makeMachine();
        targetChanged.OnManualSelect(0, peer, firstEvent);
        targetChanged.UpdatePeerRoutesAfterAuthenticatedCacheChange(peer, false, {});
        if (!targetChanged.Advance(600).empty())
            fail(L"handover_deadline_target", L"target replacement left a fallback active");

        auto replaced = makeMachine();
        replaced.OnManualSelect(0, peer, firstEvent);
        replaced.OnManualSelect(100, peer, secondEvent);
        if (!replaced.Advance(249).empty() || count(replaced.Advance(250), V2Action::Kind::SendMessage) != 1 ||
            count(replaced.Advance(600), V2Action::Kind::RequestSwitch) != 0 ||
            count(replaced.Advance(700), V2Action::Kind::RequestSwitch) != 1)
            fail(L"handover_deadline_replacement", L"a replacement event inherited the prior retry or fallback baseline");
    }
    if (!failures) std::wcout << L"DS-005 passed 1 normalization vector, 4 authentication vectors, " << messageCount
        << L" message vectors and " << stateCount << L" state-machine vectors\n";
    return failures;
}

int RunUsbSwitchVectorTests()
{
    auto root = FindRepositoryRoot();
    auto document = ReadJson(root / L"contracts/usb-switch-v1/usb-switch-vectors.json");
    int failures{}, count{};
    auto actionKind = [](UsbSwitchAction::Kind kind)
    {
        switch (kind)
        {
        case UsbSwitchAction::Kind::EstablishBaseline: return std::wstring(L"establishBaseline");
        case UsbSwitchAction::Kind::SwitchDisplay: return std::wstring(L"switchDisplay");
        case UsbSwitchAction::Kind::WakeDisplay: return std::wstring(L"wakeDisplay");
        case UsbSwitchAction::Kind::SendWakeDisplay: return std::wstring(L"sendWakeDisplay");
        case UsbSwitchAction::Kind::Report: return std::wstring(L"report");
        }
        return std::wstring{};
    };
    for (auto const& value : document.GetNamedArray(L"vectors"))
    {
        ++count;
        auto vector = value.GetObjectW(); auto initialJson = vector.GetNamedObject(L"initialState");
        UsbSwitchInitialState initial;
        initial.enabled = Bool(initialJson, L"enabled"); initial.learning = Bool(initialJson, L"learning");
        initial.safeState = Bool(initialJson, L"safeState");
        if (initialJson.GetNamedValue(L"baselinePresence").ValueType() != JsonValueType::Null)
            initial.baselinePresence = Bool(initialJson, L"baselinePresence");
        initial.collaborationWakeEnabled = Bool(initialJson, L"collaborationWakeEnabled");
        initial.collaborationProfileValid = Bool(initialJson, L"collaborationProfileValid");
        for (auto const& mappingValue : initialJson.GetNamedArray(L"displayMappings"))
        {
            auto mapping = mappingValue.GetObjectW(); std::optional<int> input;
            if (mapping.GetNamedValue(L"targetInput").ValueType() != JsonValueType::Null)
                input = static_cast<int>(mapping.GetNamedNumber(L"targetInput"));
            initial.displayMappings.push_back({ String(mapping, L"displayID"), input,
                Bool(mapping, L"available"), Bool(mapping, L"switchSucceeds") });
        }
        UsbSwitchCoordinator coordinator(std::move(initial));
        struct TimedUsb { int64_t atMs{}; UsbSwitchAction action; };
        std::vector<TimedUsb> actual;
        for (auto const& stepValue : vector.GetNamedArray(L"inputs"))
        {
            auto step = stepValue.GetObjectW(); auto atMs = static_cast<int64_t>(step.GetNamedNumber(L"atMs"));
            auto kind = String(step, L"kind"); std::vector<UsbSwitchAction> actions;
            if (kind == L"observeUSB") actions = coordinator.ObserveUsb(atMs, Bool(step, L"present"));
            else if (kind == L"configurationChanged") coordinator.ConfigurationChanged();
            else if (kind == L"receiveWakeDisplay") actions = coordinator.ReceiveWakeDisplay(atMs);
            else throw std::runtime_error("unknown USB vector input");
            for (auto& action : actions) actual.push_back({ atMs, std::move(action) });
        }
        auto expected = vector.GetNamedArray(L"expectedActions"); bool matches = actual.size() == expected.Size();
        for (uint32_t index = 0; matches && index < expected.Size(); ++index)
        {
            auto item = expected.GetAt(index).GetObjectW(); auto const& action = actual[index];
            matches = action.atMs == static_cast<int64_t>(item.GetNamedNumber(L"atMs")) && actionKind(action.action.kind) == String(item, L"kind");
            if (item.HasKey(L"displayID")) matches = matches && action.action.displayId == String(item, L"displayID");
            if (item.HasKey(L"targetInput")) matches = matches && action.action.targetInput == std::optional<int>(static_cast<int>(item.GetNamedNumber(L"targetInput")));
            if (item.HasKey(L"succeeded")) matches = matches && action.action.succeeded == std::optional<bool>(Bool(item, L"succeeded"));
            if (item.HasKey(L"reason")) matches = matches && action.action.reason == String(item, L"reason");
        }
        if (!matches) { ++failures; std::wcerr << L"FAIL " << String(vector, L"id") << L": USB actions differ\n"; }
    }
    if (!failures) std::wcout << L"DS-008 passed " << count << L" USB switching vectors\n";
    return failures;
}
