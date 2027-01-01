// HID LampArray protocol, from the "Lighting And Illumination" page of the USB HID Usage Tables.
#include "lamp.hpp"

#include <hidpi.h>
#include <setupapi.h>
#include <algorithm>
#include <cstdio>

namespace {

constexpr USAGE kPage = 0x59;
constexpr USAGE kLampArray = 0x01;
// Report collections
constexpr USAGE kAttributesReport = 0x02, kRequestReport = 0x20, kResponseReport = 0x22,
                kMultiUpdateReport = 0x50, kControlReport = 0x70;
// Fields
constexpr USAGE kLampCount = 0x03, kBoxWidth = 0x04, kKind = 0x07, kLampId = 0x21, kPositionX = 0x23,
                kRedLevels = 0x28, kGreenLevels = 0x29, kBlueLevels = 0x2A, kIntensityLevels = 0x2B,
                kMinUpdateInterval = 0x08, kAutonomous = 0x71;
constexpr ULONG kKindKeyboard = 1;
constexpr uint8_t kUpdateComplete = 1;

uint8_t scale(uint8_t value, uint8_t levels) {
    if (levels == 255) return value;
    return static_cast<uint8_t>((value * levels + 127) / 255);
}

}  // namespace

void encodeMultiUpdate(std::vector<uint8_t>& report, uint8_t reportId, const std::vector<Rgb>& colours,
                       const std::vector<LampInfo>& lamps, int first) {
    const int total = static_cast<int>(colours.size());
    const int count = total - first < kLampsPerReport ? total - first : kLampsPerReport;
    report.assign(report.size() < kMultiUpdateBytes ? kMultiUpdateBytes : report.size(), 0);
    report[0] = reportId;
    report[1] = static_cast<uint8_t>(count);
    report[2] = first + count == total ? kUpdateComplete : 0;
    for (int i = 0; i < count; ++i) {
        const int id = first + i;
        report[3 + 2 * i] = static_cast<uint8_t>(id & 0xFF);
        report[4 + 2 * i] = static_cast<uint8_t>(id >> 8);
        uint8_t* channels = &report[3 + 2 * kLampsPerReport + 4 * i];
        channels[0] = scale(colours[id].r, lamps[id].redLevels);
        channels[1] = scale(colours[id].g, lamps[id].greenLevels);
        channels[2] = scale(colours[id].b, lamps[id].blueLevels);
        // Full intensity, as the lamp defines it. (HP's driver scales the colours by it.)
        // One level would mean "on"; HP's driver would read it as 1/255, so send full instead.
        channels[3] = lamps[id].intensityLevels > 1 ? lamps[id].intensityLevels : 255;
    }
}

std::vector<std::wstring> LampDevice::lampArrays() const {
    std::vector<std::wstring> found;
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);
    HDEVINFO set = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return found;
    SP_DEVICE_INTERFACE_DATA iface{};
    iface.cbSize = sizeof(iface);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hidGuid, i, &iface); ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &need, nullptr);
        if (need < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<BYTE> buffer(need);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &iface, detail, need, nullptr, nullptr)) continue;
        // Query without access rights: most HID devices refuse read/write and none of them matter here.
        HANDLE probe = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                   0, nullptr);
        if (probe == INVALID_HANDLE_VALUE) continue;
        PHIDP_PREPARSED_DATA pp = nullptr;
        HIDP_CAPS caps{};
        if (HidD_GetPreparsedData(probe, &pp) && HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS &&
            caps.UsagePage == kPage && caps.Usage == kLampArray)
            found.push_back(detail->DevicePath);
        if (pp) HidD_FreePreparsedData(pp);
        CloseHandle(probe);
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

bool LampDevice::present(std::string& error) {
    if (!lampArrays().empty()) return true;
    error = "no supported lighting keyboard was found on this PC";
    return false;
}

bool LampDevice::open(std::string& error, const std::function<bool()>& cancelled) {
    close();
    slowestMs_ = 0;
    error = "no supported lighting keyboard was found on this PC";
    for (const std::wstring& path : lampArrays()) {
        if (cancelled()) break;
        if (openPath(path.c_str(), error, cancelled)) {
            error.clear();
            return true;
        }
        close();
    }
    return false;
}

bool LampDevice::openPath(const wchar_t* path, std::string& error, const std::function<bool()>& cancelled) {
    // Alone if possible: then no other program can queue requests behind ours.
    handle_ = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    exclusive_ = handle_ != INVALID_HANDLE_VALUE;
    if (!exclusive_)
        handle_ = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        error = "the lighting keyboard cannot be opened (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!HidD_GetPreparsedData(handle_, &preparsed_) || HidP_GetCaps(preparsed_, &caps_) != HIDP_STATUS_SUCCESS) {
        error = "cannot read the keyboard's report layout";
        return false;
    }
    USHORT count = caps_.NumberFeatureValueCaps;
    values_.resize(count);
    if (!count || HidP_GetValueCaps(HidP_Feature, values_.data(), &count, preparsed_) != HIDP_STATUS_SUCCESS) {
        error = "the keyboard has no lighting reports";
        return false;
    }
    values_.resize(count);

    HIDD_ATTRIBUTES ids{sizeof(ids), 0, 0, 0};
    if (HidD_GetAttributes(handle_, &ids)) vendor_ = ids.VendorID, product_ = ids.ProductID;

    const int attributes = reportIdFor(kAttributesReport, kLampCount);
    const int request = reportIdFor(kRequestReport, kLampId);
    const int response = reportIdFor(kResponseReport, kPositionX);
    multiReport_ = reportIdFor(kMultiUpdateReport, kLampCount);
    controlReport_ = reportIdFor(kControlReport, kAutonomous);
    if (attributes < 0 || request < 0 || response < 0 || multiReport_ < 0 || controlReport_ < 0 ||
        caps_.FeatureReportByteLength < kMultiUpdateBytes) {
        error = "the keyboard is missing a required lighting report";
        return false;
    }

    // An update report carries as many lamps as it declares. Ours is laid out for eight.
    slots_ = 0;
    for (const auto& v : values_) {
        if (v.LinkUsage != kMultiUpdateReport || v.ReportID != multiReport_) continue;
        const USAGE first = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
        const USAGE last = v.IsRange ? v.Range.UsageMax : v.NotRange.Usage;
        if (kLampId >= first && kLampId <= last) slots_ += v.ReportCount;
    }
    if (slots_ != kLampsPerReport) {
        error = "this keyboard's update report holds " + std::to_string(slots_) + " lamps; KeyGlow supports 8";
        return false;
    }

    std::vector<uint8_t> report;
    if (!newReport(attributes, report) || !readFeature(report)) {
        error = "cannot read the lamp count";
        return false;
    }
    const ULONG lampCount = get(report, kAttributesReport, kLampCount);
    const ULONG kind = get(report, kAttributesReport, kKind);
    boxWidth_ = static_cast<int>(get(report, kAttributesReport, kBoxWidth));
    minFrameMs_ = std::min<ULONG>(get(report, kAttributesReport, kMinUpdateInterval) / 1000, 1000);
    if (kind != kKindKeyboard || lampCount < 1 || lampCount > 512) {
        error = "found a lighting device that is not a keyboard";
        return false;
    }

    lamps_.assign(lampCount, LampInfo{});
    for (ULONG id = 0; id < lampCount; ++id) {
        if (cancelled()) {
            error = "cancelled";
            return false;
        }
        if (slowestMs_ > kOpenLimitMs) {
            error = "the keyboard is answering slowly: another program may be using it";
            return false;
        }
        std::vector<uint8_t> ask, answer;
        if (!newReport(request, ask) || !put(ask, kRequestReport, kLampId, id) ||
            !sendFeature(ask) || !newReport(response, answer) || !readFeature(answer)) {
            error = "cannot read lamp " + std::to_string(id);
            return false;
        }
        LampInfo& lamp = lamps_[id];
        lamp.xMicrometres = static_cast<int>(get(answer, kResponseReport, kPositionX));
        lamp.redLevels = static_cast<uint8_t>(get(answer, kResponseReport, kRedLevels));
        lamp.greenLevels = static_cast<uint8_t>(get(answer, kResponseReport, kGreenLevels));
        lamp.blueLevels = static_cast<uint8_t>(get(answer, kResponseReport, kBlueLevels));
        lamp.intensityLevels = static_cast<uint8_t>(get(answer, kResponseReport, kIntensityLevels));
    }
    return true;
}

void LampDevice::close() {
    if (preparsed_) HidD_FreePreparsedData(preparsed_);
    preparsed_ = nullptr;
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    handle_ = INVALID_HANDLE_VALUE;
    values_.clear();
    lamps_.clear();
}

float LampDevice::lampFraction(int lamp) const {
    if (boxWidth_ <= 0) return (lamp + 0.5f) / lampCount();
    float x = static_cast<float>(lamps_[lamp].xMicrometres) / boxWidth_;
    return x < 0 ? 0 : (x > 1 ? 1 : x);
}

int LampDevice::reportIdFor(USAGE collection, USAGE usage) const {
    for (const auto& v : values_) {
        const USAGE first = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
        const USAGE last = v.IsRange ? v.Range.UsageMax : v.NotRange.Usage;
        if (v.LinkUsagePage == kPage && v.LinkUsage == collection && v.UsagePage == kPage && usage >= first &&
            usage <= last)
            return v.ReportID;
    }
    return -1;
}

bool LampDevice::newReport(int reportId, std::vector<uint8_t>& report) const {
    report.assign(caps_.FeatureReportByteLength, 0);
    report[0] = static_cast<BYTE>(reportId);
    return true;
}

bool LampDevice::put(std::vector<uint8_t>& report, USAGE collection, USAGE usage, ULONG value) const {
    for (const auto& v : values_) {
        if (v.LinkUsage != collection || v.ReportID != report[0]) continue;
        const USAGE first = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
        const USAGE last = v.IsRange ? v.Range.UsageMax : v.NotRange.Usage;
        if (usage < first || usage > last) continue;
        return HidP_SetUsageValue(HidP_Feature, kPage, v.LinkCollection, usage, value, preparsed_,
                                  reinterpret_cast<PCHAR>(report.data()),
                                  (ULONG)report.size()) == HIDP_STATUS_SUCCESS;
    }
    return false;
}

ULONG LampDevice::get(const std::vector<uint8_t>& report, USAGE collection, USAGE usage) const {
    for (const auto& v : values_) {
        if (v.LinkUsage != collection || v.ReportID != report[0]) continue;
        const USAGE first = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
        const USAGE last = v.IsRange ? v.Range.UsageMax : v.NotRange.Usage;
        if (usage < first || usage > last) continue;
        ULONG value = 0;
        std::vector<uint8_t> copy = report;
        if (HidP_GetUsageValue(HidP_Feature, kPage, v.LinkCollection, usage, &value, preparsed_,
                               reinterpret_cast<PCHAR>(copy.data()), (ULONG)copy.size()) == HIDP_STATUS_SUCCESS)
            return value;
    }
    return 0;
}

// Every request goes through the gate and is timed.
bool LampDevice::request(const std::function<BOOL()>& call) {
    return gate_.run([&] {
        LARGE_INTEGER frequency, start, end;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        const bool ok = call() != FALSE;
        QueryPerformanceCounter(&end);
        lastWriteMs_ = 1000.0 * (end.QuadPart - start.QuadPart) / frequency.QuadPart;
        if (lastWriteMs_ > slowestMs_) slowestMs_ = lastWriteMs_;
        return ok;
    });
}

bool LampDevice::sendFeature(std::vector<uint8_t>& report) {
    return request([&] { return HidD_SetFeature(handle_, report.data(), (ULONG)report.size()); });
}

bool LampDevice::readFeature(std::vector<uint8_t>& report) {
    return request([&] { return HidD_GetFeature(handle_, report.data(), (ULONG)report.size()); });
}

std::string LampDevice::describe() const {
    char line[160];
    std::snprintf(line, sizeof(line), "keyboard %04X:%04X, %d lamps, slowest request while opening %.0f ms", vendor_,
                  product_, lampCount(), slowestMs_);
    return line;
}

bool LampDevice::setAutonomous(bool on) {
    if (!isOpen()) return false;
    std::vector<uint8_t> report;
    return newReport(controlReport_, report) && put(report, kControlReport, kAutonomous, on ? 1 : 0) &&
           sendFeature(report);
}

bool LampDevice::show(const std::vector<Rgb>& colours) {
    if (!isOpen() || colours.size() != lamps_.size()) return false;
    const ULONGLONG since = GetTickCount64() - lastFrame_;
    if (since < minFrameMs_) Sleep(static_cast<DWORD>(minFrameMs_ - since));  // the keyboard's own limit
    lastFrame_ = GetTickCount64();
    double slowest = 0;
    for (int first = 0; first < lampCount(); first += kLampsPerReport) {
        std::vector<uint8_t> report(caps_.FeatureReportByteLength);
        encodeMultiUpdate(report, static_cast<uint8_t>(multiReport_), colours, lamps_, first);
        if (!sendFeature(report)) return false;
        if (lastWriteMs_ > slowest) slowest = lastWriteMs_;
    }
    lastWriteMs_ = slowest;
    return true;
}
