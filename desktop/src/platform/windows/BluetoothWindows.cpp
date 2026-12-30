// Bluetooth through the Windows Runtime. Its usual C++ interface (C++/WinRT) does not work with
// MinGW, so this file uses the COM interfaces below it, which both compilers have.

#include "device/ErrorKeys.h"
#include "device/Links.h"

#include "base/Log.h"
#include "base/Strings.h"

#include <fmt/format.h>

#if B2OP_HAS_WINRT_BLUETOOTH

#include "WinRtBluetooth.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string_view>
#include <thread>

#ifdef __GNUC__
// COM objects are deleted by Release(), never through a base class.
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

namespace b2op::device
{

namespace log = base::log;
using namespace std::chrono_literals;
using base::fail;
using base::Result;
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

namespace bt = ABI::Windows::Devices::Bluetooth;
namespace adv = ABI::Windows::Devices::Bluetooth::Advertisement;
namespace gatt = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile;
namespace radios = ABI::Windows::Devices::Radios;
namespace wf = ABI::Windows::Foundation;
namespace streams = ABI::Windows::Storage::Streams;

namespace
{

// The three of device/Links.h.
constexpr GUID kService{0x6e400001, 0xb5a3, 0xf393, {0xe0, 0xa9, 0xe5, 0x0e, 0x24, 0xdc, 0xca, 0x9e}};
constexpr GUID kToHub{0x6e400002, 0xb5a3, 0xf393, {0xe0, 0xa9, 0xe5, 0x0e, 0x24, 0xdc, 0xca, 0x9e}};
constexpr GUID kFromHub{0x6e400003, 0xb5a3, 0xf393, {0xe0, 0xa9, 0xe5, 0x0e, 0x24, 0xdc, 0xca, 0x9e}};

/// IBluetoothLEDevice3 of Windows, which is missing in MinGW's headers. The order of the
/// functions matters, so the ones nobody needs here are listed too.
struct DeviceServices : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE get_DeviceAccessInformation(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestAccessAsync(IInspectable** operation) = 0;
    using Operation = wf::IAsyncOperation<gatt::GattDeviceServicesResult*>;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesAsync(Operation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesWithCacheModeAsync(bt::BluetoothCacheMode mode,
                                                                        Operation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesForUuidAsync(GUID service, Operation** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetGattServicesForUuidWithCacheModeAsync(GUID service,
                                                                               bt::BluetoothCacheMode mode,
                                                                               Operation** operation) = 0;
};
constexpr GUID kDeviceServices{0xaee9e493, 0x44ac, 0x40dc, {0xaf, 0x33, 0xb2, 0xc1, 0x3c, 0x01, 0xca, 0x46}};

// ── Windows Runtime ──────────────────────────────────────────────────────────────────────

/// Every thread that uses the Windows Runtime has to join it first. All of ours are in the
/// same apartment, the one for many threads, and may share their objects.
void joinRuntime()
{
    struct Membership
    {
        const HRESULT result = ::RoInitialize(RO_INIT_MULTITHREADED);
        ~Membership()
        {
            if (SUCCEEDED(result))
                ::RoUninitialize();
        }
    };
    thread_local const Membership membership;
}

std::unexpected<base::Error> failure(const char* what, HRESULT code)
{
    const char* key = errors::kBluetoothFailed;
    if (code == E_ACCESSDENIED)
        key = errors::kBluetoothDenied;
    else if (code == HRESULT_FROM_WIN32(ERROR_NOT_READY) || code == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_AVAILABLE))
        key = errors::kBluetoothOff;
    else if (code == REGDB_E_CLASSNOTREG)
        key = errors::kNoBluetooth;
    return fail(key, fmt::format("{}: {:#010x}", what, static_cast<std::uint32_t>(code)));
}

/// The functions of a class of the Windows Runtime that need no object.
template <class Interface>
Result<ComPtr<Interface>> statics(std::wstring_view className)
{
    HSTRING_HEADER header;
    HSTRING name = nullptr;
    ::WindowsCreateStringReference(className.data(), static_cast<UINT32>(className.size()), &header, &name);
    ComPtr<Interface> result;
    const HRESULT code =
        ::RoGetActivationFactory(name, __uuidof(Interface), reinterpret_cast<void**>(result.GetAddressOf()));
    if (FAILED(code))
        return failure("RoGetActivationFactory", code);
    return result;
}

std::string toText(HSTRING text)
{
    UINT32 size = 0;
    const wchar_t* const characters = ::WindowsGetStringRawBuffer(text, &size);
    return base::fromWide({characters, size});
}

/// What an object for a callback needs: counting references, and telling what it is.
template <class Interface>
class CallbackObject : public Interface
{
  public:
    virtual ~CallbackObject() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override
    {
        // IAgileObject: may be called from any thread.
        if (id == __uuidof(IUnknown) || id == __uuidof(Interface) || id == __uuidof(IAgileObject))
        {
            *object = static_cast<Interface*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_references; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --m_references;
        if (left == 0)
            delete this;
        return left;
    }

  private:
    std::atomic<ULONG> m_references = 1;
};

/// Sets an event when an operation is complete. Keeps the event itself, because it may outlive
/// the one who waits.
template <class T>
class Completed final : public CallbackObject<wf::IAsyncOperationCompletedHandler<T>>
{
  public:
    ~Completed() override { ::CloseHandle(event); }
    HRESULT STDMETHODCALLTYPE Invoke(wf::IAsyncOperation<T>*, AsyncStatus) override
    {
        ::SetEvent(event);
        return S_OK;
    }
    const HANDLE event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
};

/// Waits for an operation. `T` is the class it is declared with, `Value` what it really gives.
template <class Value, class T>
Result<Value> await(const char* what, HRESULT started, const ComPtr<wf::IAsyncOperation<T>>& operation,
                    const std::stop_token& stop = {}, std::chrono::milliseconds timeout = 10s)
{
    if (FAILED(started))
        return failure(what, started);
    ComPtr<Completed<T>> completed;
    completed.Attach(new Completed<T>);
    if (const HRESULT code = operation->put_Completed(completed.Get()); FAILED(code))
        return failure(what, code);
    const Clock::time_point end = Clock::now() + timeout;
    while (::WaitForSingleObject(completed->event, 50) != WAIT_OBJECT_0)
    {
        const bool late = Clock::now() >= end;
        if (!late && !stop.stop_requested())
            continue;
        ComPtr<IAsyncInfo> info;
        if (SUCCEEDED(operation.As(&info)))
            info->Cancel();
        return late ? fail(errors::kBluetoothFailed, fmt::format("{} takes too long", what))
                    : fail(errors::kCancelled, "Cancelled");
    }
    Value value{};
    if (const HRESULT code = operation->GetResults(&value); FAILED(code))
        return failure(what, code);
    return value;
}

/// For operations that give an object.
template <class Interface, class T>
Result<ComPtr<Interface>> awaitObject(const char* what, HRESULT started,
                                      const ComPtr<wf::IAsyncOperation<T>>& operation, const std::stop_token& stop = {},
                                      std::chrono::milliseconds timeout = 10s)
{
    const Result<Interface*> value = await<Interface*>(what, started, operation, stop, timeout);
    if (!value)
        return fail(value.error());
    ComPtr<Interface> object;
    object.Attach(*value);
    return object;
}

/// Calls a function for an event.
template <class Sender, class Arguments, class SenderInterface, class ArgumentsInterface>
class Listener final : public CallbackObject<wf::ITypedEventHandler<Sender, Arguments>>
{
  public:
    explicit Listener(std::function<void(SenderInterface*, ArgumentsInterface*)> function)
        : m_function(std::move(function))
    {
    }
    HRESULT STDMETHODCALLTYPE Invoke(SenderInterface* sender, ArgumentsInterface* arguments) override
    {
        m_function(sender, arguments);
        return S_OK;
    }

  private:
    std::function<void(SenderInterface*, ArgumentsInterface*)> m_function;
};

using AdvertisementListener =
    Listener<adv::BluetoothLEAdvertisementWatcher*, adv::BluetoothLEAdvertisementReceivedEventArgs*,
             adv::IBluetoothLEAdvertisementWatcher, adv::IBluetoothLEAdvertisementReceivedEventArgs>;
using ValueListener = Listener<gatt::GattCharacteristic*, gatt::GattValueChangedEventArgs*, gatt::IGattCharacteristic,
                               gatt::IGattValueChangedEventArgs>;
using ConnectionListener = Listener<bt::BluetoothLEDevice*, IInspectable*, bt::IBluetoothLEDevice, IInspectable>;

Bytes toBytes(streams::IBuffer* buffer)
{
    ComPtr<::Windows::Storage::Streams::IBufferByteAccess> access;
    UINT32 size = 0;
    byte* data = nullptr;
    if (!buffer || FAILED(buffer->get_Length(&size)) ||
        FAILED(buffer->QueryInterface(__uuidof(::Windows::Storage::Streams::IBufferByteAccess),
                                      reinterpret_cast<void**>(access.GetAddressOf()))) ||
        FAILED(access->Buffer(&data)))
        return {};
    return {data, data + size};
}

Result<ComPtr<streams::IBuffer>> toBuffer(ByteView bytes)
{
    const Result<ComPtr<streams::IBufferFactory>> factory =
        statics<streams::IBufferFactory>(L"Windows.Storage.Streams.Buffer");
    if (!factory)
        return fail(factory.error());
    ComPtr<streams::IBuffer> buffer;
    ComPtr<::Windows::Storage::Streams::IBufferByteAccess> access;
    byte* data = nullptr;
    HRESULT code = (*factory)->Create(static_cast<UINT32>(bytes.size()), &buffer);
    if (SUCCEEDED(code))
        code = buffer->QueryInterface(__uuidof(::Windows::Storage::Streams::IBufferByteAccess),
                                      reinterpret_cast<void**>(access.GetAddressOf()));
    if (SUCCEEDED(code))
        code = access->Buffer(&data);
    if (FAILED(code))
        return failure("Buffer", code);
    std::ranges::copy(bytes, data);
    buffer->put_Length(static_cast<UINT32>(bytes.size()));
    return buffer;
}

// ── Adapter and advertisements ───────────────────────────────────────────────────────────

std::string formatAddress(std::uint64_t address)
{
    std::string text;
    for (int shift = 40; shift >= 0; shift -= 8)
        text += fmt::format("{}{:02X}", text.empty() ? "" : ":", address >> shift & 0xFF);
    return text;
}

std::uint64_t parseAddress(std::string text)
{
    std::erase(text, ':');
    return std::strtoull(text.c_str(), nullptr, 16);
}

/// MinGW declares the parameter of IRadio::get_State with one "*" too many.
template <class Parameter>
HRESULT readState(radios::IRadio* radio, HRESULT (STDMETHODCALLTYPE radios::IRadio::*get)(Parameter),
                  radios::RadioState& state)
{
    return (radio->*get)(reinterpret_cast<Parameter>(&state));
}

/// Why Bluetooth cannot be used, if so.
Result<> checkAdapter(const std::stop_token& stop)
{
    const Result<ComPtr<bt::IBluetoothAdapterStatics>> adapters =
        statics<bt::IBluetoothAdapterStatics>(L"Windows.Devices.Bluetooth.BluetoothAdapter");
    if (!adapters)
        return fail(adapters.error());
    ComPtr<wf::IAsyncOperation<bt::BluetoothAdapter*>> finding;
    const HRESULT code = (*adapters)->GetDefaultAsync(&finding);
    const Result<ComPtr<bt::IBluetoothAdapter>> adapter =
        awaitObject<bt::IBluetoothAdapter>("GetDefaultAsync", code, finding, stop);
    if (!adapter)
        return fail(adapter.error());
    boolean lowEnergy = FALSE;
    if (!*adapter || FAILED((*adapter)->get_IsLowEnergySupported(&lowEnergy)) || !lowEnergy)
        return fail(errors::kNoAdapter, "There is no adapter for Bluetooth LE");

    ComPtr<wf::IAsyncOperation<radios::Radio*>> asking;
    const HRESULT asked = (*adapter)->GetRadioAsync(&asking);
    const Result<ComPtr<radios::IRadio>> radio = awaitObject<radios::IRadio>("GetRadioAsync", asked, asking, stop);
    radios::RadioState state = radios::RadioState_Unknown;
    if (radio && *radio && SUCCEEDED(readState(radio->Get(), &radios::IRadio::get_State, state)) &&
        (state == radios::RadioState_Off || state == radios::RadioState_Disabled))
        return fail(errors::kBluetoothOff, "The radio is off");
    return {};
}

/// Calls `found` for every advertisement of a hub until it returns true or a stop is requested.
Result<> watchAdvertisements(const std::function<bool(const BleDevice&)>& found, const std::stop_token& stop,
                             std::optional<std::chrono::milliseconds> limit = std::nullopt)
{
    if (Result<> usable = checkAdapter(stop); !usable)
        return usable;
    HSTRING_HEADER header;
    HSTRING name = nullptr;
    constexpr std::wstring_view className = L"Windows.Devices.Bluetooth.Advertisement.BluetoothLEAdvertisementWatcher";
    ::WindowsCreateStringReference(className.data(), static_cast<UINT32>(className.size()), &header, &name);
    ComPtr<IInspectable> object;
    if (const HRESULT code = ::RoActivateInstance(name, &object); FAILED(code))
        return failure("BluetoothLEAdvertisementWatcher", code);
    ComPtr<adv::IBluetoothLEAdvertisementWatcher> watcher;
    if (const HRESULT code = object.As(&watcher); FAILED(code))
        return failure("IBluetoothLEAdvertisementWatcher", code);
    // Also asks for the second part of the advertisement, which has the name.
    watcher->put_ScanningMode(adv::BluetoothLEScanningMode_Active);

    struct Seen
    {
        std::string name;
        std::map<std::uint16_t, Bytes> data;
    };
    struct State
    {
        std::mutex mutex;
        std::map<std::uint64_t, Seen> devices;
        bool finished = false;
        std::function<bool(const BleDevice&)> found;
    };
    const auto state = std::make_shared<State>();
    state->found = found;

    ComPtr<AdvertisementListener> listener;
    listener.Attach(new AdvertisementListener([state](adv::IBluetoothLEAdvertisementWatcher*,
                                                      adv::IBluetoothLEAdvertisementReceivedEventArgs* arguments) {
        UINT64 address = 0;
        INT16 signal = 0;
        ComPtr<adv::IBluetoothLEAdvertisement> advertisement;
        if (FAILED(arguments->get_BluetoothAddress(&address)) || FAILED(arguments->get_Advertisement(&advertisement)))
            return;
        arguments->get_RawSignalStrengthInDBm(&signal);
        const std::lock_guard lock(state->mutex);
        if (state->finished)
            return;
        // The two parts of an advertisement come one after the other.
        Seen& seen = state->devices[address];
        HSTRING text = nullptr;
        if (SUCCEEDED(advertisement->get_LocalName(&text)))
        {
            if (std::string localName = toText(text); !localName.empty())
                seen.name = std::move(localName);
            ::WindowsDeleteString(text);
        }
        ComPtr<wf::Collections::IVector<adv::BluetoothLEManufacturerData*>> entries;
        UINT32 count = 0;
        if (SUCCEEDED(advertisement->get_ManufacturerData(&entries)))
            entries->get_Size(&count);
        for (UINT32 i = 0; i < count; ++i)
        {
            ComPtr<adv::IBluetoothLEManufacturerData> entry;
            UINT16 company = 0;
            ComPtr<streams::IBuffer> data;
            if (SUCCEEDED(entries->GetAt(i, &entry)) && SUCCEEDED(entry->get_CompanyId(&company)) &&
                SUCCEEDED(entry->get_Data(&data)))
                seen.data[company] = toBytes(data.Get());
        }
        if (isHubAdvertisement(seen.name, seen.data))
            state->finished = state->found({formatAddress(address), seen.name, signal});
    }));
    EventRegistrationToken token{};
    watcher->add_Received(listener.Get(), &token);
    if (const HRESULT code = watcher->Start(); FAILED(code))
        return failure("Start", code);

    Result<> result;
    const std::optional<Clock::time_point> end = limit ? std::optional(Clock::now() + *limit) : std::nullopt;
    while (!stop.stop_requested() && (!end || Clock::now() < *end))
    {
        {
            const std::lock_guard lock(state->mutex);
            if (state->finished)
                break;
        }
        adv::BluetoothLEAdvertisementWatcherStatus status{};
        if (SUCCEEDED(watcher->get_Status(&status)) && status == adv::BluetoothLEAdvertisementWatcherStatus_Aborted)
        {
            result = fail(errors::kBluetoothOff, "The search was aborted");
            break;
        }
        std::this_thread::sleep_for(50ms);
    }
    watcher->remove_Received(token);
    watcher->Stop();
    const std::lock_guard lock(state->mutex);
    state->finished = true; // no call after this function
    return result;
}

// ── Transport ────────────────────────────────────────────────────────────────────────────

void closeObject(const auto& object)
{
    ComPtr<wf::IClosable> closable;
    if (object && SUCCEEDED(object.As(&closable)))
        closable->Close();
}

class BleTransport final : public Transport
{
  public:
    BleTransport(std::string address, std::string name) : m_address(std::move(address)), m_name(std::move(name)) {}
    ~BleTransport() override { close(); }

    LinkKind kind() const override { return LinkKind::Bluetooth; }
    std::string name() const override { return m_name; }
    bool hasFastWrite() const override { return true; }
    std::size_t maxPayload() const override { return m_payload; }
    void setMaxPayload(std::size_t bytes) override { m_payload = blePayload(bytes + 3); }

    Result<> open(Callbacks callbacks, std::stop_token stop) override
    {
        joinRuntime();
        if (Result<> usable = checkAdapter(stop); !usable)
            return usable;
        {
            const std::lock_guard lock(m_events->mutex);
            m_events->callbacks = std::move(callbacks);
        }
        Result<> connected = connect(stop);
        if (!connected && m_device && !errors::isCancelled(connected.error()) &&
            connected.error().key != errors::kNoHubService)
        {
            // What Windows remembers about a hub that was switched off and on may be wrong.
            log::debug("Bluetooth: {}, trying again", connected.error().detail);
            release();
            std::this_thread::sleep_for(500ms);
            connected = connect(stop);
        }
        if (!connected)
        {
            release();
            return connected;
        }
        const std::lock_guard lock(m_events->mutex);
        if (m_events->broken)
            return fail(errors::kLost, "The link broke at once");
        m_events->open = true;
        log::debug("Bluetooth: connected, {} bytes per write", m_payload.load());
        return {};
    }

    void close() override
    {
        joinRuntime();
        {
            // No callback runs after this.
            const std::lock_guard lock(m_events->mutex);
            m_events->open = false;
            m_events->callbacks = {};
        }
        const std::lock_guard lock(m_mutex);
        release();
    }

    Result<> write(ByteView bytes) override
    {
        while (!bytes.empty())
        {
            const ByteView piece = bytes.first(std::min(bytes.size(), m_payload ? m_payload.load() : blePayload(0)));
            if (Result<> written = writePiece(piece, gatt::GattWriteOption_WriteWithResponse); !written)
                return written;
            bytes = bytes.subspan(piece.size());
        }
        return {};
    }

    Result<> writeFast(ByteView bytes) override
    {
        return writePiece(bytes, gatt::GattWriteOption_WriteWithoutResponse);
    }

  private:
    /// Shared with the listeners, which Windows may call late.
    struct Events
    {
        std::mutex mutex;
        Callbacks callbacks;
        bool open = false;
        bool broken = false;
        bool warned = false;
    };

    Result<ComPtr<bt::IBluetoothLEDevice>> findDevice(const std::stop_token& stop) const
    {
        const Result<ComPtr<bt::IBluetoothLEDeviceStatics>> devices =
            statics<bt::IBluetoothLEDeviceStatics>(L"Windows.Devices.Bluetooth.BluetoothLEDevice");
        if (!devices)
            return fail(devices.error());
        for (const bool second : {false, true})
        {
            ComPtr<wf::IAsyncOperation<bt::BluetoothLEDevice*>> finding;
            const HRESULT code = (*devices)->FromBluetoothAddressAsync(parseAddress(m_address), &finding);
            Result<ComPtr<bt::IBluetoothLEDevice>> device =
                awaitObject<bt::IBluetoothLEDevice>("FromBluetoothAddressAsync", code, finding, stop);
            if (!device || *device)
                return device;
            if (second)
                break;
            // Windows only knows devices whose advertisement it has seen not long ago.
            if (const Result<> seen =
                    watchAdvertisements([&](const BleDevice& found) { return found.address == m_address; }, stop, 10s);
                !seen)
                return fail(seen.error());
            if (stop.stop_requested())
                return fail(errors::kCancelled, "Cancelled");
        }
        return fail(errors::kHubNotFound, m_address + " was not found");
    }

    static Result<> check(const char* what, gatt::GattCommunicationStatus status)
    {
        switch (status)
        {
        case gatt::GattCommunicationStatus_Success:
            return {};
        case gatt::GattCommunicationStatus_Unreachable:
            return fail(errors::kHubNotFound, fmt::format("{}: the device cannot be reached", what));
        case gatt::GattCommunicationStatus_AccessDenied:
            return fail(errors::kBluetoothDenied, fmt::format("{}: access denied", what));
        default:
            return fail(errors::kBluetoothFailed, fmt::format("{}: status {}", what, static_cast<int>(status)));
        }
    }

    Result<ComPtr<gatt::IGattCharacteristic>> findCharacteristic(const ComPtr<gatt::IGattDeviceService3>& service,
                                                                 const GUID& id, const std::stop_token& stop) const
    {
        ComPtr<wf::IAsyncOperation<gatt::GattCharacteristicsResult*>> finding;
        const HRESULT code =
            service->GetCharacteristicsForUuidWithCacheModeAsync(id, bt::BluetoothCacheMode_Uncached, &finding);
        const Result<ComPtr<gatt::IGattCharacteristicsResult>> result =
            awaitObject<gatt::IGattCharacteristicsResult>("GetCharacteristics", code, finding, stop);
        if (!result)
            return fail(result.error());
        gatt::GattCommunicationStatus status{};
        (*result)->get_Status(&status);
        if (const Result<> good = check("GetCharacteristics", status); !good)
            return fail(good.error());
        ComPtr<wf::Collections::IVectorView<gatt::GattCharacteristic*>> list;
        ComPtr<gatt::IGattCharacteristic> characteristic;
        if (FAILED((*result)->get_Characteristics(&list)) || FAILED(list->GetAt(0, &characteristic)))
            return fail(errors::kNoHubService, "A characteristic of the Nordic UART service is missing");
        return characteristic;
    }

    Result<> connect(const std::stop_token& stop)
    {
        log::debug("Bluetooth: connecting {}", m_address);
        Result<ComPtr<bt::IBluetoothLEDevice>> device = findDevice(stop);
        if (!device)
            return fail(std::move(device.error()));
        m_device = *device;
        if (m_name.empty() || m_name == m_address)
        {
            HSTRING name = nullptr;
            if (SUCCEEDED(m_device->get_Name(&name)))
                m_name = toText(name);
            ::WindowsDeleteString(name);
        }
        {
            const std::lock_guard lock(m_events->mutex);
            m_events->broken = false;
        }
        ComPtr<ConnectionListener> connection;
        connection.Attach(new ConnectionListener([events = m_events](bt::IBluetoothLEDevice* sender, IInspectable*) {
            bt::BluetoothConnectionStatus status{};
            if (FAILED(sender->get_ConnectionStatus(&status)) || status != bt::BluetoothConnectionStatus_Disconnected)
                return;
            const std::lock_guard lock(events->mutex);
            events->broken = true;
            if (std::exchange(events->open, false))
                events->callbacks.lost();
        }));
        m_device->add_ConnectionStatusChanged(connection.Get(), &m_connectionToken);

        // Asking for the services, and not for what Windows remembers of them, connects.
        ComPtr<DeviceServices> deviceServices;
        if (const HRESULT code =
                m_device->QueryInterface(kDeviceServices, reinterpret_cast<void**>(deviceServices.GetAddressOf()));
            FAILED(code))
            return failure("IBluetoothLEDevice3", code);
        ComPtr<wf::IAsyncOperation<gatt::GattDeviceServicesResult*>> finding;
        const HRESULT code = deviceServices->GetGattServicesForUuidWithCacheModeAsync(
            kService, bt::BluetoothCacheMode_Uncached, &finding);
        const Result<ComPtr<gatt::IGattDeviceServicesResult>> services =
            awaitObject<gatt::IGattDeviceServicesResult>("GetGattServices", code, finding, stop, 20s);
        if (!services)
            return fail(services.error());
        gatt::GattCommunicationStatus status{};
        (*services)->get_Status(&status);
        if (Result<> good = check("GetGattServices", status); !good)
            return good;
        ComPtr<wf::Collections::IVectorView<gatt::GattDeviceService*>> list;
        ComPtr<gatt::IGattDeviceService> service;
        if (FAILED((*services)->get_Services(&list)) || FAILED(list->GetAt(0, &service)) ||
            FAILED(service.As(&m_service)))
            return fail(errors::kNoHubService, "The device has no Nordic UART service");

        // Windows would end a connection that nothing uses for a while.
        if (SUCCEEDED(m_service->get_Session(&m_session)))
            m_session->put_MaintainConnection(TRUE);

        Result<ComPtr<gatt::IGattCharacteristic>> toHub = findCharacteristic(m_service, kToHub, stop);
        if (!toHub)
            return fail(std::move(toHub.error()));
        Result<ComPtr<gatt::IGattCharacteristic>> fromHub = findCharacteristic(m_service, kFromHub, stop);
        if (!fromHub)
            return fail(std::move(fromHub.error()));
        m_toHub = *toHub;
        m_fromHub = *fromHub;

        ComPtr<ValueListener> value;
        value.Attach(new ValueListener(
            [events = m_events](gatt::IGattCharacteristic*, gatt::IGattValueChangedEventArgs* arguments) {
                ComPtr<streams::IBuffer> buffer;
                if (FAILED(arguments->get_CharacteristicValue(&buffer)))
                    return;
                const Bytes bytes = toBytes(buffer.Get());
                const std::lock_guard lock(events->mutex);
                if (bytes.empty())
                {
                    // Windows gives an empty value instead of one that is longer than the 512
                    // bytes that Bluetooth allows. Firmware up to 2.7 sends such ones when the
                    // adapter has large packets, so long answers do not arrive.
                    if (!std::exchange(events->warned, true))
                        log::warning("Bluetooth: the hub sends values of more than 512 bytes, which Windows drops");
                    return;
                }
                if (events->callbacks.data)
                    events->callbacks.data(bytes);
            }));
        m_fromHub->add_ValueChanged(value.Get(), &m_valueToken);
        ComPtr<wf::IAsyncOperation<gatt::GattCommunicationStatus>> subscribing;
        const HRESULT started = m_fromHub->WriteClientCharacteristicConfigurationDescriptorAsync(
            gatt::GattClientCharacteristicConfigurationDescriptorValue_Notify, &subscribing);
        const Result<gatt::GattCommunicationStatus> subscribed =
            await<gatt::GattCommunicationStatus>("Notify", started, subscribing, stop);
        if (!subscribed)
            return fail(subscribed.error());
        if (Result<> good = check("Notify", *subscribed); !good)
            return good;

        UINT16 packet = 0;
        if (m_session && SUCCEEDED(m_session->get_MaxPduSize(&packet)) && packet > 0)
            m_payload = blePayload(packet);
        return {};
    }

    /// Windows disconnects when nobody has any of these objects any more.
    void release()
    {
        if (m_fromHub)
            m_fromHub->remove_ValueChanged(m_valueToken);
        if (m_device)
            m_device->remove_ConnectionStatusChanged(m_connectionToken);
        closeObject(m_session);
        closeObject(m_service);
        closeObject(m_device);
        m_toHub.Reset();
        m_fromHub.Reset();
        m_session.Reset();
        m_service.Reset();
        m_device.Reset();
    }

    Result<> writePiece(ByteView piece, gatt::GattWriteOption option)
    {
        joinRuntime();
        const Result<ComPtr<streams::IBuffer>> buffer = toBuffer(piece);
        if (!buffer)
            return fail(buffer.error());
        const std::lock_guard lock(m_mutex);
        {
            const std::lock_guard events(m_events->mutex);
            if (!m_events->open)
                return fail(errors::kLost, "Not connected");
        }
        // The hub may be out of buffers for a moment.
        for (const auto pause : {20ms, 50ms, 100ms, 0ms})
        {
            ComPtr<wf::IAsyncOperation<gatt::GattCommunicationStatus>> writing;
            const HRESULT started = m_toHub->WriteValueWithOptionAsync(buffer->Get(), option, &writing);
            const Result<gatt::GattCommunicationStatus> written =
                await<gatt::GattCommunicationStatus>("Write", started, writing);
            const Result<> good = written ? check("Write", *written) : fail(written.error());
            if (good)
                return {};
            log::debug("Bluetooth: {}", good.error().detail);
            if (pause == 0ms)
                return good;
            std::this_thread::sleep_for(pause);
        }
        return {};
    }

    const std::string m_address;
    std::string m_name;
    std::atomic<std::size_t> m_payload = 0;
    const std::shared_ptr<Events> m_events = std::make_shared<Events>();

    std::mutex m_mutex; // for the objects
    ComPtr<bt::IBluetoothLEDevice> m_device;
    ComPtr<gatt::IGattDeviceService3> m_service;
    ComPtr<gatt::IGattSession> m_session;
    ComPtr<gatt::IGattCharacteristic> m_toHub;
    ComPtr<gatt::IGattCharacteristic> m_fromHub;
    EventRegistrationToken m_connectionToken{};
    EventRegistrationToken m_valueToken{};
};

class WindowsBluetooth final : public Bluetooth
{
  public:
    Result<> check(std::stop_token stop) override
    {
        joinRuntime();
        return checkAdapter(stop);
    }

    Result<> scan(std::function<void(const BleDevice&)> found, std::stop_token stop) override
    {
        joinRuntime();
        return watchAdvertisements(
            [&](const BleDevice& device) {
                found(device);
                return false;
            },
            stop);
    }

    std::unique_ptr<Transport> transport(const std::string& address, const std::string& name) override
    {
        return std::make_unique<BleTransport>(address, name);
    }
};

} // namespace

std::unique_ptr<Bluetooth> systemBluetooth()
{
    return std::make_unique<WindowsBluetooth>();
}

} // namespace b2op::device

#else // the compiler's headers are too old

namespace b2op::device
{

namespace
{

class NoBluetooth final : public Bluetooth
{
  public:
    base::Result<> check(std::stop_token) override { return base::fail(errors::kNotInBuild, "Built without Bluetooth"); }
    base::Result<> scan(std::function<void(const BleDevice&)>, std::stop_token) override
    {
        return base::fail(errors::kNotInBuild, "Built without Bluetooth");
    }
    std::unique_ptr<Transport> transport(const std::string&, const std::string&) override { return nullptr; }
};

} // namespace

std::unique_ptr<Bluetooth> systemBluetooth()
{
    return std::make_unique<NoBluetooth>();
}

} // namespace b2op::device

#endif
