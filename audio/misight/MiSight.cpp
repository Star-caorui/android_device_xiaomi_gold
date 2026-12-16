/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

namespace android {

class EventData {
  public:
    virtual ~EventData() = default;
    virtual void put(const std::string& key, const std::string& value) = 0;
    virtual void put(const std::string& key, short value) = 0;
    virtual void put(const std::string& key, int value) = 0;
    virtual void put(const std::string& key, float value) = 0;
    virtual void put(const std::string& key, long value) = 0;
    virtual void put(const std::string& key, EventData* value) = 0;
    virtual void append(const std::string& key, const std::string& value) = 0;
    virtual void append(const std::string& key, short value) = 0;
    virtual void append(const std::string& key, int value) = 0;
    virtual void append(const std::string& key, float value) = 0;
    virtual void append(const std::string& key, long value) = 0;
    virtual void append(const std::string& key, EventData* value) = 0;
    virtual bool parseJson(const std::string& payload) = 0;
    virtual std::string toJson() = 0;
    virtual std::unique_ptr<EventData> clone() = 0;

    size_t mParamCount = 0;
};

class JsonEventData : public EventData {
  public:
    ~JsonEventData() override = default;
    void put(const std::string&, const std::string&) override {}
    void put(const std::string&, short) override {}
    void put(const std::string&, int) override {}
    void put(const std::string&, float) override {}
    void put(const std::string&, long) override {}
    void put(const std::string&, EventData*) override {}
    void append(const std::string&, const std::string&) override {}
    void append(const std::string&, short) override {}
    void append(const std::string&, int) override {}
    void append(const std::string&, float) override {}
    void append(const std::string&, long) override {}
    void append(const std::string&, EventData*) override {}
    bool parseJson(const std::string&) override { return true; }
    std::string toJson() override { return "{}"; }
    std::unique_ptr<EventData> clone() override { return std::make_unique<JsonEventData>(); }

  protected:
    uint8_t mReserved[40]{};
};

static_assert(sizeof(JsonEventData) == 0x38, "JsonEventData size must match stock ABI");

class MiEvent {
  public:
    explicit MiEvent(unsigned int eventId);
    MiEvent(const MiEvent& other);
    MiEvent(const MiEvent&& other);
    virtual ~MiEvent();

    MiEvent& operator=(const MiEvent& other);
    MiEvent& operator=(const MiEvent&& other);

    void copyMiEvent(const MiEvent& other);
    uint32_t getNowSeconds();
    std::string flatten();
    std::string flattenJson();
    bool setPayload(const std::string& payload);
    int report();

    MiEvent& putBool(const std::string& key, bool value);
    MiEvent& putInt(const std::string& key, int value);
    MiEvent& putInt(const std::string& key, const std::vector<int>& values);
    MiEvent& putShort(const std::string& key, short value);
    MiEvent& putShort(const std::string& key, const std::vector<short>& values);
    MiEvent& putFloat(const std::string& key, float value);
    MiEvent& putFloat(const std::string& key, const std::vector<float>& values);
    MiEvent& putLong(const std::string& key, long value);
    MiEvent& putLong(const std::string& key, const std::vector<long>& values);
    MiEvent& putString(const std::string& key, const std::string& value);
    MiEvent& putString(const std::string& key, const std::vector<std::string>& values);
    MiEvent& putMiEvent(const std::string& key, MiEvent& value);
    MiEvent& putMiEvent(const std::string& key, std::vector<MiEvent>& values);

    uint32_t mEventId = 0;
    uint32_t mTime = 0;
    std::unique_ptr<EventData> mPayload;
};

static_assert(sizeof(MiEvent) == 0x18, "MiEvent size must match stock ABI");

MiEvent::MiEvent(unsigned int eventId)
    : mEventId(eventId), mTime(getNowSeconds()), mPayload(std::make_unique<JsonEventData>()) {}

MiEvent::MiEvent(const MiEvent& other) {
    copyMiEvent(other);
}

MiEvent::MiEvent(const MiEvent&& other) {
    copyMiEvent(other);
}

MiEvent::~MiEvent() {
    mPayload.reset();
}

MiEvent& MiEvent::operator=(const MiEvent& other) {
    if (this != &other) {
        copyMiEvent(other);
    }
    return *this;
}

MiEvent& MiEvent::operator=(const MiEvent&& other) {
    if (this != &other) {
        copyMiEvent(other);
    }
    return *this;
}

void MiEvent::copyMiEvent(const MiEvent& other) {
    mEventId = other.mEventId;
    mTime = other.mTime;
    mPayload = other.mPayload ? other.mPayload->clone() : std::make_unique<JsonEventData>();
}

uint32_t MiEvent::getNowSeconds() {
    struct timespec ts{};
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        return static_cast<uint32_t>(ts.tv_sec);
    }
    return 0;
}

std::string MiEvent::flatten() {
    return {};
}

std::string MiEvent::flattenJson() {
    return mPayload ? mPayload->toJson() : "{}";
}

bool MiEvent::setPayload(const std::string& payload) {
    return mPayload ? mPayload->parseJson(payload) : false;
}

int MiEvent::report() {
    return 0;
}

MiEvent& MiEvent::putBool(const std::string&, bool) {
    return *this;
}

MiEvent& MiEvent::putInt(const std::string&, int) {
    return *this;
}

MiEvent& MiEvent::putInt(const std::string&, const std::vector<int>&) {
    return *this;
}

MiEvent& MiEvent::putShort(const std::string&, short) {
    return *this;
}

MiEvent& MiEvent::putShort(const std::string&, const std::vector<short>&) {
    return *this;
}

MiEvent& MiEvent::putFloat(const std::string&, float) {
    return *this;
}

MiEvent& MiEvent::putFloat(const std::string&, const std::vector<float>&) {
    return *this;
}

MiEvent& MiEvent::putLong(const std::string&, long) {
    return *this;
}

MiEvent& MiEvent::putLong(const std::string&, const std::vector<long>&) {
    return *this;
}

MiEvent& MiEvent::putString(const std::string&, const std::string&) {
    return *this;
}

MiEvent& MiEvent::putString(const std::string&, const std::vector<std::string>&) {
    return *this;
}

MiEvent& MiEvent::putMiEvent(const std::string&, MiEvent&) {
    return *this;
}

MiEvent& MiEvent::putMiEvent(const std::string&, std::vector<MiEvent>&) {
    return *this;
}

class MiSight {
  public:
    static int sendEvent(MiEvent& event);
    static int sendEvent(int eventId, const std::string& jsonPayload);
};

int MiSight::sendEvent(MiEvent& event) {
    return event.report();
}

int MiSight::sendEvent(int, const std::string&) {
    return 0;
}

}  // namespace android

extern "C" int sendEventMisight(int eventId, const char* jsonPayload) {
    (void)eventId;
    (void)jsonPayload;
    return 0;
}

extern "C" int sendEventMisightF(int eventId, const char* fmt, ...) {
    (void)eventId;
    (void)fmt;
    return 0;
}
