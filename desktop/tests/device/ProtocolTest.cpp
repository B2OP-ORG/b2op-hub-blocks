#include "device/Protocol.h"
#include "device/Messages.h"

#include "base/Files.h"
#include "base/Json.h"

#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>
#include <random>

using namespace b2op;
using namespace b2op::device;

namespace
{

/// Messages as the web app encodes them: scripts/export-desktop.mjs.
const base::Json& golden()
{
    static const base::Json json = base::readJsonFile(B2OP_TEST_DATA "/golden/protocol.json").value();
    return json;
}

std::string string(const base::Json& json)
{
    return json.get<std::string>();
}

std::string hex(ByteView bytes)
{
    std::string text;
    for (const std::uint8_t byte : bytes)
        text += fmt::format("{:02x}", byte);
    return text;
}

Bytes unhex(const std::string& text)
{
    Bytes bytes;
    for (std::size_t i = 0; i < text.size(); i += 2)
        bytes.push_back(static_cast<std::uint8_t>(std::stoi(text.substr(i, 2), nullptr, 16)));
    return bytes;
}

Bytes counting(std::size_t size)
{
    Bytes bytes;
    for (std::size_t i = 0; i < size; ++i)
        bytes.push_back(static_cast<std::uint8_t>(i));
    return bytes;
}

std::vector<Frame> parse(ByteView bytes, std::size_t pieceSize = SIZE_MAX)
{
    std::vector<Frame> frames;
    FrameParser parser([&](const Frame& frame) { frames.push_back(frame); });
    while (!bytes.empty())
    {
        const std::size_t size = std::min(pieceSize, bytes.size());
        parser.feed(bytes.first(size));
        bytes = bytes.subspan(size);
    }
    return frames;
}

} // namespace

TEST_CASE("Message types and commands are those of the web app")
{
    std::size_t kinds = 0;
#define CHECK_KIND(name, number, text, since)                                                                          \
    CHECK(golden()["kinds"][text] == number);                                                                          \
    CHECK(kindName(number) == text);                                                                                   \
    ++kinds;
    B2OP_KINDS(CHECK_KIND)
    CHECK(kinds == golden()["kinds"].size());
    std::size_t commands = 0;
#define CHECK_COMMAND(name, number, text, since)                                                                       \
    CHECK(golden()["commands"][text] == number);                                                                       \
    CHECK(commandName(number) == text);                                                                                \
    ++commands;
    B2OP_COMMANDS(CHECK_COMMAND)
    CHECK(commands == golden()["commands"].size());
    CHECK_FALSE(kindName(0x77));
    CHECK_FALSE(commandName(0x77));
}

TEST_CASE("The feature table is that of the web app")
{
    const base::Json& versions = golden()["features"];
    CHECK(Features::newestMinor() + 1 == static_cast<int>(versions.size()));
    for (int minor = 0; minor < static_cast<int>(versions.size()); ++minor)
    {
        CAPTURE(minor);
        const base::Json& expected = versions[static_cast<std::size_t>(minor)];
        const Features& features = Features::of({1, minor, 300});
#define CHECK_KIND_FEATURE(name, number, text, since) CHECK(features.has(Kind::name) == expected["kinds"][text]);
        B2OP_KINDS(CHECK_KIND_FEATURE)
#define CHECK_COMMAND_FEATURE(name, number, text, since) CHECK(features.has(Command::name) == expected["cmds"][text]);
        B2OP_COMMANDS(CHECK_COMMAND_FEATURE)
        CHECK(features.has(Capability::FastUpload) == expected["flags"]["FAST_UPLOAD"]);
        CHECK(features.has(Capability::ExecEval) == expected["flags"]["EXEC_EVAL"]);
        CHECK(features.has(Capability::PagedLs) == expected["flags"]["PAGED_LS"]);
    }
    CHECK(&Features::of({1, 200, 0}) == &Features::of({1, Features::newestMinor(), 0}));
    CHECK(Features::of({1, 0, 0}).hasCommand(0x77)); // unknown here, so the hub decides
    CHECK_FALSE(Features::of({1, 2, 0}).hasCommand(static_cast<std::uint8_t>(Command::HubSetName)));
}

TEST_CASE("Protocol versions")
{
    CHECK(ProtocolVersion::parse(0x01000000) == ProtocolVersion{1, 0, 0});
    CHECK(ProtocolVersion::parse(0x0102012C) == ProtocolVersion{1, 2, 300});
    CHECK(ProtocolVersion::parse(0x0203000A).toString() == "2.3.10");
    CHECK(ProtocolVersion{1, 10, 0} > ProtocolVersion{1, 9, 5});
}

TEST_CASE("Lengths and frames are encoded as in the web app")
{
    for (const base::Json& entry : golden()["varints"])
    {
        const auto value = entry[0].get<std::uint32_t>();
        const Bytes bytes = encodeVarint(value);
        CHECK(hex(bytes) == string(entry[1]));
        CHECK(decodeVarint(bytes, 0) == std::pair{value, bytes.size()});
        CHECK_FALSE(decodeVarint(ByteView(bytes).first(bytes.size() - 1), 0));
    }
    for (const base::Json& entry : golden()["frames"])
    {
        const Bytes frame = makeFrame(entry["kind"].get<std::uint8_t>(), entry["seq"].get<std::uint8_t>(),
                                      entry["flags"].get<std::uint8_t>(), counting(entry["size"]));
        CHECK(hex(frame) == string(entry["frame"]));
    }
    // All 32 bits fit into five bytes.
    CHECK(decodeVarint(encodeVarint(0xFFFFFFFF), 0) == std::pair{0xFFFFFFFFu, std::size_t{5}});
}

TEST_CASE("Frames are found in pieces of any size")
{
    Bytes stream;
    std::vector<Frame> expected;
    for (const std::size_t size : {0u, 1u, 127u, 128u, 1500u})
    {
        expected.push_back({static_cast<std::uint8_t>(Kind::Data), static_cast<std::uint8_t>(size), 0, counting(size)});
        append(stream, makeFrame(Kind::Data, expected.back().sequence, 0, expected.back().payload));
    }
    for (const std::size_t pieceSize : {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{7}, std::size_t{20},
                                        std::size_t{182}, stream.size()})
    {
        CAPTURE(pieceSize);
        CHECK(parse(stream, pieceSize) == expected);
    }
    // Cut in two at every position.
    for (std::size_t cut = 0; cut <= stream.size(); ++cut)
    {
        std::vector<Frame> frames;
        FrameParser parser([&](const Frame& frame) { frames.push_back(frame); });
        parser.feed(ByteView(stream).first(cut));
        parser.feed(ByteView(stream).subspan(cut));
        REQUIRE(frames == expected);
    }
}

TEST_CASE("Garbage between frames is skipped")
{
    const Bytes good = makeFrame(Kind::Ok, 5, 0, counting(10));
    const auto parsesAfter = [&](std::string_view garbage) {
        CAPTURE(std::string(garbage));
        Bytes stream(garbage.begin(), garbage.end());
        append(stream, good);
        append(stream, asBytes("\r\n"));
        append(stream, good);
        const std::vector<Frame> frames = parse(stream);
        REQUIRE(frames.size() == 2);
        CHECK(frames[0].sequence == 5);
        CHECK(frames[1].payload == counting(10));
    };
    parsesAfter("");
    parsesAfter("rst:0x1 (POWERON_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)\r\n");
    // A start byte in a text: the length that follows makes sense, the flags do not.
    parsesAfter("~/esp32 ");
    parsesAfter("a ~~~ b ~");
    // A length that nothing has.
    parsesAfter("~\xFF\xFF\xFF\xFF\x7F");
    parsesAfter("~\xFF\xFF\xFF");
}

TEST_CASE("A frame that does not end gives back what it swallowed")
{
    std::vector<Frame> frames;
    FrameParser parser([&](const Frame& frame) { frames.push_back(frame); });
    const Bytes good = makeFrame(Kind::Ok, 5, 0, counting(10));
    Bytes damaged = makeFrame(Kind::Ok, 4, 0, counting(10));
    damaged[1] = 120;
    parser.feed(damaged);
    parser.feed(good);
    CHECK(frames.empty());
    CHECK(parser.insideFrame());
    parser.giveUp();
    REQUIRE(frames.size() == 1);
    CHECK(frames[0].sequence == 5);
    CHECK_FALSE(parser.insideFrame());
}

TEST_CASE("The parser survives anything")
{
    std::mt19937 random(20261211); // the same in every run
    std::size_t frames = 0;
    std::size_t largest = 0;
    FrameParser parser([&](const Frame& frame) {
        ++frames;
        largest = std::max(largest, frame.payload.size());
        // Nor do the decoders trust it.
        (void)decodeHello(frame.payload);
        (void)decodeFolder(frame.payload);
        (void)decodeTwoPaths(frame.payload);
        (void)decodeLive(frame.payload);
        (void)decodeNet(frame.payload);
        (void)decodeRemote(frame.payload, {{0, RemoteType::Text}, {1, RemoteType::Int}, {2, RemoteType::Bool}});
        (void)formatEcho(frame);
    });
    for (int round = 0; round < 60'000; ++round)
    {
        Bytes piece(random() % 40);
        for (std::uint8_t& byte : piece)
        {
            // Small numbers and start bytes are more interesting.
            const unsigned choice = random() % 8;
            byte = static_cast<std::uint8_t>(choice == 0 ? kFrameStart : choice < 5 ? random() % 8 : random());
        }
        if (random() % 4 == 0)
        {
            Bytes frame = makeFrame(static_cast<std::uint8_t>(random()), 0, 0, piece);
            if (random() % 2 == 0)
                frame[random() % frame.size()] ^= static_cast<std::uint8_t>(1u << random() % 8);
            piece = std::move(frame);
        }
        parser.feed(piece);
    }
    CHECK(frames > 1000);
    CHECK(largest <= FrameParser::kMaxPayload);
}

TEST_CASE("HELLO")
{
    const Hello hub = decodeHello(unhex(golden()["hello"]["hub"])).value();
    CHECK(hub.version == ProtocolVersion{1, 8, 0}); // what the web app simulates
    CHECK(hub.boardName == "B2OP Hub");
    CHECK(hub.boardVersion == "1.0.0");
    CHECK(hub.firmware == "v1.1.0");
    CHECK(hub.deviceName == "Rex");
    CHECK(hub.chipId == "A1B2C3D4E5F6");
    REQUIRE(hub.caps);
    CHECK(hub.caps->features.back() == "live");
    CHECK(hub.caps->pins.empty());

    const Hello generic = decodeHello(unhex(golden()["hello"]["generic"])).value();
    CHECK(generic.version == ProtocolVersion{1, 4, 2});
    CHECK(generic.caps->pins == builtInBoards()[1].pins);
    CHECK(hex(encodeHello(generic)) == string(golden()["hello"]["generic"]));

    const Hello old = decodeHello(unhex(golden()["hello"]["old"])).value();
    CHECK(old.version == ProtocolVersion{1, 2, 0});
    CHECK(old.deviceName.empty());
    CHECK_FALSE(old.caps);

    SUBCASE("Firmware before 1.0.0 had one byte for the version")
    {
        Bytes payload{3};
        append(payload, asBytes(std::string_view("B2OP Hub\0v1.1.0\0v2.2.0\0", 24)));
        const Hello hello = decodeHello(payload).value();
        CHECK(hello.version == ProtocolVersion{});
        CHECK(hello.boardName == "B2OP Hub");
        CHECK(hello.firmware == "v2.2.0");
    }
    SUBCASE("Fields of the future are ignored")
    {
        Bytes payload = unhex(golden()["hello"]["hub"]);
        append(payload, asBytes(std::string_view("future\0", 7)));
        CHECK(decodeHello(payload)->deviceName == "Rex");
    }
    CHECK_FALSE(decodeHello({}));
}

TEST_CASE("The hub gets the local time")
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::uint64_t sent = localTimeForHub(now);
    // Wherever this runs: at most 14 hours from UTC, and to the millisecond the same.
    const auto utc = duration_cast<milliseconds>(now.time_since_epoch()).count();
    CHECK(std::abs(static_cast<long long>(sent) - utc) <= 14 * 3'600'000);
    CHECK((static_cast<long long>(sent) - utc) % 900'000 == 0); // whole quarters of an hour
    CHECK(hex(encodeHelloRequest(0x0102030405060708)) == "0102030405060708");
}

TEST_CASE("Pages of the trash")
{
    const TrashPage page{{{"s000001-abc", "/sd/új.py", false, 1'798'000'000, 12},
                          {"f000002-0", "/lib", true, 3, 0xFFFFFFFF}},
                         "s000003-x"};
    const Bytes bytes = encodeTrashPage(page);
    const std::optional<TrashPage> back = decodeTrashPage(bytes);
    REQUIRE(back);
    CHECK(back->items == page.items);
    CHECK(back->next == page.next);
    // Cut anywhere: an error or fewer items, never something made up. Only the end of the last
    // path may be missing without a notice.
    for (std::size_t size = 0; size < bytes.size(); ++size)
    {
        const std::optional<TrashPage> cut = decodeTrashPage(ByteView(bytes).first(size));
        if (cut)
            CHECK((cut->items.size() < 2 || size >= bytes.size() - std::string("/lib").size() - 1));
    }
    CHECK(encodeTrashRequest(TrashOp::Put, "/a") == Bytes{1, '/', 'a'});
    CHECK(encodeTrashRestore("f1", "/b") == Bytes{3, 2, 'f', '1', '/', 'b'});
    CHECK_FALSE(encodeTrashRestore("f1", std::string(256, 'x')));
}

TEST_CASE("Folders and pairs of paths")
{
    const std::vector<DirEntry> entries{{"main.py", false}, {"lib", true}, {"Árvíz", true}};
    CHECK(decodeFolder(encodeFolder(entries)) == entries);
    CHECK(decodeFolder({}).empty());
    const Bytes cut{1, 'a'};
    CHECK(decodeFolder(cut) == std::vector<DirEntry>{{"a", true}});

    const base::Json& paths = golden()["twoPaths"];
    const Bytes payload = encodeTwoPaths(paths["from"].get<std::string>(), paths["to"].get<std::string>()).value();
    CHECK(hex(payload) == string(paths["payload"]));
    CHECK(decodeTwoPaths(payload) == std::pair{string(paths["from"]), string(paths["to"])});
    CHECK_FALSE(decodeTwoPaths(ByteView(payload).first(payload.size() - 1)));
    CHECK_FALSE(encodeTwoPaths(std::string(256, 'x'), "/a"));
}

TEST_CASE("Live state")
{
    const Bytes payload = unhex(golden()["live"]);
    const LiveFrame frame = decodeLive(payload).value();
    CHECK(frame.buttons == LiveFrame::Buttons{0b10, 0b11});
    CHECK(frame.orientation == Orientation{1.5f, -170.25f, 0.125f});
    CHECK(frame.battery == LiveFrame::Battery{7821, 64, 2});
    CHECK(frame.portTypes == std::map<std::uint8_t, std::uint16_t>{{0, 48}, {5, 0}});
    CHECK(frame.portValues == std::vector<LiveFrame::PortValue>{{0, 2, {90}}, {1, 5, {1, -2.5f, 1024}}});
    REQUIRE(frame.motion);
    CHECK(frame.motion->acceleration == std::array<float, 3>{1, 2, 1000.5f});
    CHECK(frame.motion->rotation == std::array<float, 3>{-3, 4, 5});
    CHECK(frame.motion->calibrated);
    CHECK(hex(encodeLive(frame)) == string(golden()["live"]));

    CHECK_FALSE(decodeLive({}));
    const Bytes noState{0x01};
    CHECK_FALSE(decodeLive(noState));
    CHECK_FALSE(decodeLive(ByteView(payload).first(payload.size() - 1)));
    const Bytes unknownField{0x80, 0x01, 1, 2, 0x77, 9, 9};
    CHECK(decodeLive(unknownField)->buttons == LiveFrame::Buttons{1, 2});
}

TEST_CASE("Live messages are merged")
{
    LiveFrame state;
    state.merge(
        {.buttons = LiveFrame::Buttons{1, 1}, .portTypes = {{0, 48}}, .portValues = {{0, 2, {10}}, {1, 0, {5}}}});
    state.merge({.buttons = LiveFrame::Buttons{0, 4}, .portValues = {{0, 2, {11}}, {0, 3, {7}}}});
    CHECK(state.buttons == LiveFrame::Buttons{0, 5});
    CHECK(state.portValues == std::vector<LiveFrame::PortValue>{{1, 0, {5}}, {0, 2, {11}}, {0, 3, {7}}});
    // Another device on port 0: its values start anew.
    state.merge({.portTypes = {{0, 61}}});
    CHECK(state.portValues == std::vector<LiveFrame::PortValue>{{1, 0, {5}}});
}

TEST_CASE("Messages between hubs")
{
    for (const base::Json& entry : golden()["net"])
    {
        const Bytes payload = unhex(entry["payload"]);
        const NetEvent event = decodeNet(payload).value();
        CHECK(formatNetValue(event.value) == string(entry["value"]));
        CHECK(encodeNet(event) == payload);
        for (std::size_t size = 0; size < payload.size(); ++size)
            CHECK_FALSE(decodeNet(ByteView(payload).first(size)));
    }
    const NetEvent event = decodeNet(unhex(golden()["net"][1]["payload"])).value();
    CHECK(event.received);
    CHECK(event.peer == "Rex");
    CHECK(event.name == "speed");
    CHECK(event.value == RemoteValue(std::int32_t{-40}));
}

TEST_CASE("Copies of the Bluetooth traffic as text")
{
    for (const base::Json& entry : golden()["echo"])
    {
        Frame frame{entry["kind"].get<std::uint8_t>(), entry["seq"].get<std::uint8_t>(), flags::kEcho,
                    unhex(entry["payload"])};
        if (string(entry["direction"]) == "rx")
            frame.flags |= flags::kEchoRx;
        CHECK(formatEcho(frame) == string(entry["text"]));
    }
}

TEST_CASE("Hardware commands")
{
    const base::Json& payloads = golden()["commandPayloads"];
    CHECK(hex(encodeCommand(Command::HubGetBattery)) == string(payloads["HUB_GET_BATTERY"]));
    CHECK(hex(encodeCommand(Command::HubGetButtons)) == string(payloads["HUB_GET_BUTTONS"]));
    CHECK(hex(encodeCommand(Command::HubGetOrientation)) == string(payloads["HUB_GET_ORIENTATION"]));
    CHECK(hex(encodeCommand(Command::PortGetValue, {3, 2, 0})) == string(payloads["PORT_GET_VALUE"]));
    CHECK(hex(encodeCommand(Command::PortGetDeviceType, {5})) == string(payloads["PORT_GET_DEVICE_TYPE"]));

    const Bytes battery{0x1F, 0x40, 80};
    CHECK(decodeBattery(battery)->millivolts == 8000);
    CHECK(decodeBattery(battery)->percent == 80);
    CHECK_FALSE(decodeBattery(ByteView(battery).first(2)));
    CHECK_FALSE(decodeOrientation(battery));
    CHECK_FALSE(decodeButtons({}));
    CHECK(decodeDeviceType(battery) == 0x1F40);
}

// ── Remote controller ────────────────────────────────────────────────────────────────────

TEST_CASE("Remote controller messages are encoded as in the web app")
{
    const std::vector<RemoteDefinition> definitions{{0, RemoteType::Int, "speed"},
                                                    {1, RemoteType::Float, "gain"},
                                                    {2, RemoteType::Bool, "light"},
                                                    {255, RemoteType::Text, "üzenet"}};
    std::string accents;
    for (int i = 0; i < 200; ++i)
        accents += "é";
    const std::vector<RemoteEntry> values{{0, std::int32_t{-40}}, {1, 0.5f}, {2, true}, {255, accents}};

    std::vector<Bytes> entries;
    RemoteTypes types;
    for (const RemoteDefinition& definition : definitions)
    {
        entries.push_back(encodeRemoteDefinition(definition));
        types[definition.id] = definition.type;
    }
    const std::vector<Bytes> define = packRemote(RemoteOp::Define, entries);
    REQUIRE(define.size() == 1);
    CHECK(hex(define[0]) == string(golden()["remote"]["define"][0]));
    CHECK(decodeRemote(define[0], {}) == RemoteEvent(RemoteDefined{definitions}));

    entries.clear();
    for (const RemoteEntry& value : values)
        entries.push_back(encodeRemoteEntry(value));
    const std::vector<Bytes> set = packRemote(RemoteOp::Set, entries);
    CHECK(hex(set[0]) == string(golden()["remote"]["set"][0]));
    const auto changed = std::get<RemoteChanged>(decodeRemote(set[0], types).value());
    REQUIRE(changed.values.size() == 4);
    CHECK(changed.values[0] == values[0]);
    CHECK(std::get<std::string>(changed.values[3].value).size() == 254); // cut between two letters

    entries.clear();
    for (int id = 0; id < 40; ++id)
        entries.push_back(
            encodeRemoteDefinition({static_cast<std::uint8_t>(id), RemoteType::Int, std::string(20, 'n')}));
    const std::vector<Bytes> packed = packRemote(RemoteOp::Define, entries, 100);
    REQUIRE(packed.size() == golden()["remote"]["packed"].size());
    for (std::size_t i = 0; i < packed.size(); ++i)
        CHECK(hex(packed[i]) == string(golden()["remote"]["packed"][i]));
}

TEST_CASE("Remote values that make no sense")
{
    using Value = RemoteValue;
    CHECK(convertRemoteValue(Value(1e12f), RemoteType::Int) == Value(std::int32_t{0x7FFFFFFF}));
    CHECK(convertRemoteValue(Value(-1e12f), RemoteType::Int) == Value(std::int32_t{-0x7FFFFFFF - 1}));
    CHECK(convertRemoteValue(Value(2.6f), RemoteType::Int) == Value(std::int32_t{3}));
    CHECK(convertRemoteValue(Value(std::string("12")), RemoteType::Float) == Value(12.0f));
    CHECK(convertRemoteValue(Value(std::string("x")), RemoteType::Int) == Value(std::int32_t{0}));
    CHECK(convertRemoteValue(Value(std::int32_t{3}), RemoteType::Bool) == Value(true));
    CHECK(convertRemoteValue(Value(1.5f), RemoteType::Text) == Value(std::string("1.5")));
    CHECK_FALSE(isRemoteName(""));
    CHECK(isRemoteName(std::string(32, 'x')));
    CHECK_FALSE(isRemoteName(std::string(33, 'x')));
}

TEST_CASE("Damaged remote messages end where they stop to make sense")
{
    CHECK_FALSE(decodeRemote({}, {}));
    const Bytes badOp{9, 1};
    CHECK_FALSE(decodeRemote(badOp, {}));
    const Bytes unknownId{2, 0, 1, 2, 3, 4};
    CHECK(decodeRemote(unknownId, {}) == RemoteEvent(RemoteChanged{}));
    const Bytes cutValue{2, 0, 1, 2};
    CHECK(decodeRemote(cutValue, {{0, RemoteType::Int}}) == RemoteEvent(RemoteChanged{}));
    const Bytes badType{1, 0, 9, 1, 'a'};
    CHECK(decodeRemote(badType, {}) == RemoteEvent(RemoteDefined{}));
    const Bytes clear{3, 4, 5};
    CHECK(decodeRemote(clear, {}) == RemoteEvent(RemoteCleared{{4, 5}}));
}

// ── Boards ───────────────────────────────────────────────────────────────────────────────

TEST_CASE("Features and pins of a board")
{
    CHECK(parseFeatureList("").empty());
    CHECK(parseFeatureList("lpf2, lcd,,lpf2,future") == std::vector<std::string>{"lpf2", "lcd", "future"});

    CHECK(parsePinList("").empty());
    const std::vector<BoardPin> pins = parsePinList("0:ps:BOOT,1:apx:,x:a:,1:p:,-2:a:,48:p:RGB LED,7");
    CHECK(pins == std::vector<BoardPin>{{0, false, true, true, "BOOT"},
                                        {1, true, true, false, ""},
                                        {48, false, true, false, "RGB LED"},
                                        {7, false, false, false, ""}});
    CHECK(parsePinList(formatPinList(pins)) == pins);
}

TEST_CASE("Board profiles")
{
    const BoardProfile& hub = builtInBoards().front();
    CHECK(hub.portName(0) == "A");
    CHECK(hub.portName(6) == "LED");
    CHECK(hub.portName(99).empty());

    // A board shows only what it says it has.
    const BoardProfile partial = boardProfile("B2OP Hub", {{"lpf2", "battery"}, {}});
    CHECK(partial.liveSections == std::vector{LiveSection::Battery, LiveSection::Ports});
    CHECK_FALSE(partial.has("lcd"));

    const BoardProfile prototype = boardProfile("Proto X", {{"imu"}, parsePinList("5:a:LED")});
    CHECK(prototype.model == "Proto X");
    CHECK(prototype.liveSections == std::vector{LiveSection::Orientation});
    CHECK(prototype.pins.size() == 1);

    const BoardProfile generic = boardProfile(kGenericEsp32S3Model, {{"net", "live"}, {}});
    CHECK(generic.liveSections.empty());
    const std::vector<BoardPin>& pins = builtInBoards()[1].pins;
    CHECK(pins.size() == 31);
    CHECK(std::ranges::count_if(pins, &BoardPin::adc) == 18);
    CHECK(std::ranges::count_if(pins, &BoardPin::strapping) == 4);
}
