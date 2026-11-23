#include <server_mp/checkpoint_archive.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace
{
    void Require(bool condition, const char *message)
    {
        if (!condition)
        {
            std::fprintf(stderr, "FAIL: %s\n", message);
            std::exit(1);
        }
    }
}

int main()
{
    using namespace checkpoint;
    Identity identity{"fixture_map", "fixture-campaign", 0x12345678, {13, 32, 24}, {1, 2, 3}};
    constexpr std::array<uint8_t, 3> payload{11, 22, 33};
    Sections sections{};
    for (size_t index = 0; index < sections.size(); ++index)
        sections[index] = {static_cast<Section>(index + 1), static_cast<uint16_t>(index + 1), payload};

    std::vector<uint8_t> image;
    Require(Encode(identity, sections, image), "encode one complete world image");
    Require(image[8] == 0x78 && image[9] == 0x56 && image[10] == 0x34 && image[11] == 0x12,
        "write checksum in fixed little endian order");
    Identity inspected;
    Require(ReadIdentity(image, inspected) && inspected == identity, "read saved map and content before loading it");
    Sections decoded{};
    Require(Decode(image, identity, decoded), "decode matching world image");
    for (size_t index = 0; index < sections.size(); ++index)
    {
        Require(sections[index].kind == decoded[index].kind, "retain section kind");
        Require(sections[index].version == decoded[index].version, "retain section version");
        Require(std::ranges::equal(sections[index].payload, decoded[index].payload), "retain section bytes");
    }

    for (size_t length = 0; length < image.size(); ++length)
        Require(!Decode(std::span(image).first(length), identity, decoded), "reject truncated image");
    Require(decoded[0].kind == Section::World && decoded[0].payload.size() == payload.size(),
        "failed decode leaves caller's output unchanged");
    Identity different = identity;
    ++different.scriptChecksum[1];
    Require(!Decode(image, different, decoded), "reject different script program");
    different = identity;
    ++different.collisionChecksum;
    Require(!Decode(image, different, decoded), "reject different collision world");
    different = identity;
    ++different.contentDigest[2];
    Require(!Decode(image, different, decoded), "reject different asset dependency set");
    different = identity;
    different.contentProfile = "different-profile";
    Require(!Decode(image, different, decoded), "reject different gameplay profile");

    auto unsupportedVersion = image;
    ++unsupportedVersion[4];
    Require(!Decode(unsupportedVersion, identity, decoded), "reject unknown format version");
    auto trailingBytes = image;
    trailingBytes.push_back(0);
    Require(!Decode(trailingBytes, identity, decoded), "reject trailing data");
    Require(!ReadIdentity(trailingBytes, inspected) && inspected == identity,
        "cold inspection rejects incomplete framing and preserves caller output");

    Sections incomplete = sections;
    incomplete.back().payload = {};
    const auto original = image;
    Require(!Encode(identity, incomplete, image) && image == original, "reject incomplete capture without changing output");
    incomplete = sections;
    incomplete.back().kind = Section::World;
    Require(!Encode(identity, incomplete, image), "reject repeated section kind");
    different = identity;
    different.mapName = "maps/fixture_map";
    Require(!Encode(different, sections, image), "map identity takes a map name without a directory");

    Store store;
    constexpr uint64_t firstWorld = 1;
    constexpr uint64_t secondWorld = 2;
    store.BeginWorld(firstWorld);
    const int32_t first = store.Request(firstWorld, SavePolicy::StageOnly);
    Require(first > 0 && store.PendingId() == first, "queue first capture");
    Require(!store.Request(firstWorld, SavePolicy::StageOnly), "reject a second pending request");
    Require(!store.Capture(secondWorld, first, identity, sections), "ignore capture from a different world epoch");
    Require(store.Capture(firstWorld, first, identity, sections), "capture complete requested image");
    Require(store.State() == CaptureState::Staged && store.CommittedBytes().empty(), "stage without committing");
    Require(!store.Commit(firstWorld, first + 1), "reject a different save ID");
    Require(store.Commit(firstWorld, first), "commit staged image");
    Require(store.Commit(firstWorld, first), "allow repeated commit of the same save");
    Require(Decode(store.CommittedBytes(), identity, decoded), "committed image can be decoded");

    const int32_t failed = store.Request(firstWorld, SavePolicy::CommitOnCapture);
    Require(failed > first && !store.Capture(firstWorld, failed, identity, incomplete), "fail incomplete capture");
    Require(store.State() == CaptureState::Failed && std::ranges::equal(store.CommittedBytes(), original),
        "capture failure preserves last committed image");

    const int32_t cancelled = store.Request(firstWorld, SavePolicy::StageOnly);
    store.BeginWorld(secondWorld);
    Require(store.State() == CaptureState::Idle, "retire old world request");
    Require(!store.Capture(firstWorld, cancelled, identity, sections), "reject retired capture after world replacement");
    Require(!store.Commit(secondWorld, first), "reject commit from a retired epoch");
    Require(Decode(store.CommittedBytes(), identity, decoded), "committed image survives world replacement");

    const int32_t automatic = store.Request(secondWorld, SavePolicy::CommitOnCapture);
    Require(automatic > cancelled && store.Capture(secondWorld, automatic, identity, sections), "capture a new world image");
    Require(store.State() == CaptureState::Committed && Decode(store.CommittedBytes(), identity, decoded),
        "publish a complete automatic capture");

    const int32_t missingState = store.Request(secondWorld, SavePolicy::StageOnly);
    Require(store.FailCapture(secondWorld, missingState) && store.State() == CaptureState::Failed, "report a provider failure");
    Require(!store.Commit(secondWorld, missingState) && Decode(store.CommittedBytes(), identity, decoded),
        "provider failure does not replace committed image");
    std::puts("PASS: checkpoint archive framing, identity, and capture transactions");
}
