/* winrt_bt.h — the Windows Runtime interfaces the game's Bluetooth LE uses (bt_windows_le.c), declared here: the toolchain's
 * headers (mingw-w64) lack the GATT server's and a few of the client's.
 *
 * An interface is a pointer to a table of functions: IUnknown's three, IInspectable's three, then its own in the order of its
 * metadata. WINRT_INTERFACE opens one with its id, WINRT_METHOD is a function the game calls with its arguments, WINRT_SLOT
 * keeps the place of one it does not; those after the last one called are left out. The names are the ones Microsoft's
 * metadata gives as read by its own windows-rs, which tools/dev/winrt_check.py compares these with: the ids, the order and
 * the handlers' computed ids. .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#ifndef BUST_NET_WINRT_BT_H
#define BUST_NET_WINRT_BT_H

#include <windows.h>

typedef void *winrt_string;     /* an HSTRING (NULL the empty one) */
typedef unsigned char winrt_bool;

#define WINRT_INTERFACE(name, a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) \
	static GUID const iid_##name __attribute__((unused)) = { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } }; \
	typedef struct name { struct name##_table const *table; } name; \
	struct name##_table { \
		HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, GUID const *id, void **out); \
		ULONG (STDMETHODCALLTYPE *AddRef)(void *self); \
		ULONG (STDMETHODCALLTYPE *Release)(void *self); \
		void *GetIids, *GetRuntimeClassName, *GetTrustLevel;
#define WINRT_METHOD(name, ...) HRESULT (STDMETHODCALLTYPE *name)(void *self, __VA_ARGS__);
#define WINRT_METHOD0(name) HRESULT (STDMETHODCALLTYPE *name)(void *self);
#define WINRT_SLOT(name) void *name;
#define WINRT_END };

/* o->method(...) */
#define WINRT_CALL(o, method, ...) ((o)->table->method((o), __VA_ARGS__))
#define WINRT_CALL0(o, method) ((o)->table->method((o)))

/* ---- the foundation ---- */

WINRT_INTERFACE(IInspectable_, 0xaf86e2e0, 0xb12d, 0x4c6a, 0x9c, 0x5a, 0xd7, 0xaa, 0x65, 0x10, 0x1e, 0x90)
WINRT_END

/* An operation under way: its status (WINRT_ASYNC_*). */
WINRT_INTERFACE(IAsyncInfo_, 0x00000036, 0x0000, 0x0000, 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46)
	WINRT_SLOT(Id)
	WINRT_METHOD(Status, int *status)
	WINRT_METHOD(ErrorCode, HRESULT *code)
	WINRT_METHOD0(Cancel)
	WINRT_METHOD0(Close)
WINRT_END

/* IAsyncOperation<T> and IVector<T>, IVectorView<T>: an id for each T, never asked for (the calls return the interface
 * itself). `result` and `item` point to a T. */
WINRT_INTERFACE(IAsyncOperation_, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
	WINRT_SLOT(SetCompleted)
	WINRT_SLOT(Completed)
	WINRT_METHOD(GetResults, void *result)
WINRT_END

WINRT_INTERFACE(IVector_, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
	WINRT_METHOD(GetAt, UINT32 index, void *item)
	WINRT_METHOD(Size, UINT32 *size)
WINRT_END

WINRT_INTERFACE(IClosable, 0x30d5a829, 0x7fa4, 0x4026, 0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e)
	WINRT_METHOD0(Close)
WINRT_END

WINRT_INTERFACE(IBuffer, 0x905a0fe0, 0xbc53, 0x11df, 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda)
	WINRT_METHOD(Capacity, UINT32 *bytes)
	WINRT_METHOD(Length, UINT32 *bytes)
	WINRT_METHOD(SetLength, UINT32 bytes)
WINRT_END

WINRT_INTERFACE(IBufferFactory, 0x71af914d, 0xc10f, 0x484b, 0xbc, 0x50, 0x14, 0xbc, 0x62, 0x3b, 0x3a, 0x27)
	WINRT_METHOD(Create, UINT32 capacity, IBuffer **buffer)
WINRT_END

/* A buffer's memory: an interface on IUnknown, without IInspectable's three. */
static GUID const iid_IBufferByteAccess __attribute__((unused)) = { 0x905a0fef, 0xbc53, 0x11df, { 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda } };
typedef struct IBufferByteAccess { struct IBufferByteAccess_table const *table; } IBufferByteAccess;
struct IBufferByteAccess_table {
	HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, GUID const *id, void **out);
	ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
	ULONG (STDMETHODCALLTYPE *Release)(void *self);
	HRESULT (STDMETHODCALLTYPE *Buffer)(void *self, unsigned char **bytes);
};

/* An event's handler, TypedEventHandler<Sender, Args>: the game's own objects, on IUnknown. */
typedef struct winrt_handler { struct winrt_handler_table const *table; } winrt_handler;
struct winrt_handler_table {
	HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, GUID const *id, void **out);
	ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
	ULONG (STDMETHODCALLTYPE *Release)(void *self);
	HRESULT (STDMETHODCALLTYPE *Invoke)(void *self, void *sender, void *args);
};
/* their ids, the version 5 UUIDs of "pinterface({...};sender;args)" */
#define WINRT_HANDLER(name, sender, args, a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) \
	static GUID const iid_##name __attribute__((unused)) = { a, b, c, { d0, d1, d2, d3, d4, d5, d6, d7 } };
WINRT_HANDLER(heard_handler, BluetoothLEAdvertisementWatcher, BluetoothLEAdvertisementReceivedEventArgs,
	0x90eb4eca, 0xd465, 0x5ea0, 0xa6, 0x1c, 0x03, 0x3c, 0x8c, 0x5e, 0xce, 0xf2)
WINRT_HANDLER(notified_handler, GattCharacteristic, GattValueChangedEventArgs,
	0xc1f420f6, 0x6292, 0x5760, 0xa2, 0xc9, 0x9d, 0xdf, 0x98, 0x68, 0x3c, 0xfc)
WINRT_HANDLER(written_handler, GattLocalCharacteristic, GattWriteRequestedEventArgs,
	0xed61a2fb, 0x7d2a, 0x5ba3, 0x8e, 0xbf, 0x8a, 0xd8, 0x78, 0xe5, 0x39, 0xa9)

/* ---- the radio and the search ---- */

WINRT_INTERFACE(IBluetoothAdapter, 0x7974f04c, 0x5f7a, 0x4a34, 0x92, 0x25, 0xa8, 0x55, 0xf8, 0x4b, 0x1a, 0x8b)
	WINRT_SLOT(DeviceId)
	WINRT_SLOT(BluetoothAddress)
	WINRT_SLOT(IsClassicSupported)
	WINRT_METHOD(IsLowEnergySupported, winrt_bool *yes)
	WINRT_METHOD(IsPeripheralRoleSupported, winrt_bool *yes)
	WINRT_METHOD(IsCentralRoleSupported, winrt_bool *yes)
WINRT_END

WINRT_INTERFACE(IBluetoothAdapterStatics, 0x8b02fb6a, 0xac4c, 0x4741, 0x86, 0x61, 0x8e, 0xab, 0x7d, 0x17, 0xea, 0x9f)
	WINRT_SLOT(GetDeviceSelector)
	WINRT_SLOT(FromIdAsync)
	WINRT_METHOD(GetDefaultAsync, IAsyncOperation_ **adapter)
WINRT_END

WINRT_INTERFACE(IBluetoothLEAdvertisementDataSection, 0xd7213314, 0x3a43, 0x40f9, 0xb6, 0xf0, 0x92, 0xbf, 0xef, 0xc3, 0x4a, 0xe3)
	WINRT_METHOD(DataType, UINT8 *type)
	WINRT_SLOT(SetDataType)
	WINRT_METHOD(Data, IBuffer **data)
WINRT_END

WINRT_INTERFACE(IBluetoothLEAdvertisement, 0x066fb2b7, 0x33d1, 0x4e7d, 0x83, 0x67, 0xcf, 0x81, 0xd0, 0xf7, 0x96, 0x53)
	WINRT_SLOT(Flags)
	WINRT_SLOT(SetFlags)
	WINRT_METHOD(LocalName, winrt_string *name)
	WINRT_SLOT(SetLocalName)
	WINRT_METHOD(ServiceUuids, IVector_ **uuids)
	WINRT_SLOT(ManufacturerData)
	WINRT_METHOD(DataSections, IVector_ **sections)
WINRT_END

WINRT_INTERFACE(IBluetoothLEAdvertisementReceivedEventArgs, 0x27987ddf, 0xe596, 0x41be, 0x8d, 0x43, 0x9e, 0x67, 0x31, 0xd4, 0xa9, 0x13)
	WINRT_METHOD(RawSignalStrengthInDBm, INT16 *dbm)
	WINRT_METHOD(BluetoothAddress, UINT64 *address)
	WINRT_SLOT(AdvertisementType)
	WINRT_SLOT(Timestamp)
	WINRT_METHOD(Advertisement, IBluetoothLEAdvertisement **advertisement)
WINRT_END

/* Windows 10 2004 and later */
WINRT_INTERFACE(IBluetoothLEAdvertisementReceivedEventArgs2, 0x12d9c87b, 0x0399, 0x5f0e, 0xa3, 0x48, 0x53, 0xb0, 0x2b, 0x6b, 0x16, 0x2e)
	WINRT_METHOD(BluetoothAddressType, int *type)
WINRT_END

WINRT_INTERFACE(IBluetoothLEAdvertisementWatcher, 0xa6ac336f, 0xf3d3, 0x4297, 0x8d, 0x6c, 0xc8, 0x1e, 0xa6, 0x62, 0x3f, 0x40)
	WINRT_SLOT(MinSamplingInterval)
	WINRT_SLOT(MaxSamplingInterval)
	WINRT_SLOT(MinOutOfRangeTimeout)
	WINRT_SLOT(MaxOutOfRangeTimeout)
	WINRT_METHOD(Status, int *status)
	WINRT_SLOT(ScanningMode)
	WINRT_METHOD(SetScanningMode, int mode)
	WINRT_SLOT(SignalStrengthFilter)
	WINRT_SLOT(SetSignalStrengthFilter)
	WINRT_SLOT(AdvertisementFilter)
	WINRT_SLOT(SetAdvertisementFilter)
	WINRT_METHOD0(Start)
	WINRT_METHOD0(Stop)
	WINRT_METHOD(Received, winrt_handler *handler, INT64 *token)
	WINRT_METHOD(RemoveReceived, INT64 token)
WINRT_END

/* ---- a device and its service (the guest's side) ---- */

WINRT_INTERFACE(IBluetoothLEDevice, 0xb5ee2f7b, 0x4ad8, 0x4642, 0xac, 0x48, 0x80, 0xa0, 0xb5, 0x00, 0xe8, 0x87)
	WINRT_SLOT(DeviceId)
	WINRT_SLOT(Name)
	WINRT_SLOT(GattServices)
	WINRT_METHOD(ConnectionStatus, int *status)
WINRT_END

/* Windows 10 1703 and later */
WINRT_INTERFACE(IBluetoothLEDevice3, 0xaee9e493, 0x44ac, 0x40dc, 0xaf, 0x33, 0xb2, 0xc1, 0x3c, 0x01, 0xca, 0x46)
	WINRT_SLOT(DeviceAccessInformation)
	WINRT_SLOT(RequestAccessAsync)
	WINRT_SLOT(GetGattServicesAsync)
	WINRT_SLOT(GetGattServicesWithCacheModeAsync)
	WINRT_SLOT(GetGattServicesForUuidAsync)
	WINRT_METHOD(GetGattServicesForUuidWithCacheModeAsync, GUID uuid, int cache, IAsyncOperation_ **result)
WINRT_END

/* Windows 11 and later */
WINRT_INTERFACE(IBluetoothLEDevice6, 0xca7190ef, 0x0cae, 0x573c, 0xa1, 0xca, 0xe1, 0xfc, 0x5b, 0xfc, 0x39, 0xe2)
	WINRT_SLOT(GetConnectionParameters)
	WINRT_SLOT(GetConnectionPhy)
	WINRT_METHOD(RequestPreferredConnectionParameters, void *parameters, IInspectable_ **request)
WINRT_END

WINRT_INTERFACE(IBluetoothLEPreferredConnectionParametersStatics, 0x0e3e8edc, 0x2751, 0x55aa, 0xa8, 0x38, 0x8f, 0xae, 0xee, 0x81, 0x8d, 0x72)
	WINRT_SLOT(Balanced)
	WINRT_METHOD(ThroughputOptimized, IInspectable_ **parameters)
WINRT_END

WINRT_INTERFACE(IBluetoothLEDeviceStatics, 0xc8cf1a19, 0xf0b6, 0x4bf0, 0x86, 0x89, 0x41, 0x30, 0x3d, 0xe2, 0xd9, 0xf4)
	WINRT_SLOT(FromIdAsync)
	WINRT_METHOD(FromBluetoothAddressAsync, UINT64 address, IAsyncOperation_ **device)
WINRT_END

WINRT_INTERFACE(IBluetoothLEDeviceStatics2, 0x5f12c06b, 0x3bac, 0x43e8, 0xad, 0x16, 0x56, 0x32, 0x71, 0xbd, 0x41, 0xc2)
	WINRT_SLOT(GetDeviceSelectorFromPairingState)
	WINRT_SLOT(GetDeviceSelectorFromConnectionStatus)
	WINRT_SLOT(GetDeviceSelectorFromDeviceName)
	WINRT_SLOT(GetDeviceSelectorFromBluetoothAddress)
	WINRT_SLOT(GetDeviceSelectorFromBluetoothAddressWithBluetoothAddressType)
	WINRT_SLOT(GetDeviceSelectorFromAppearance)
	WINRT_METHOD(FromBluetoothAddressWithBluetoothAddressTypeAsync, UINT64 address, int type, IAsyncOperation_ **device)
WINRT_END

WINRT_INTERFACE(IBluetoothDeviceId, 0xc17949af, 0x57c1, 0x4642, 0xbc, 0xce, 0xe6, 0xc0, 0x6b, 0x20, 0xae, 0x76)
	WINRT_METHOD(Id, winrt_string *id)
WINRT_END

WINRT_INTERFACE(IGattSession, 0xd23b5143, 0xe04e, 0x4c24, 0x99, 0x9c, 0x9c, 0x25, 0x6f, 0x98, 0x56, 0xb1)
	WINRT_METHOD(DeviceId, IBluetoothDeviceId **id)
	WINRT_SLOT(CanMaintainConnection)
	WINRT_METHOD(SetMaintainConnection, winrt_bool on)
	WINRT_SLOT(MaintainConnection)
	WINRT_METHOD(MaxPduSize, UINT16 *bytes)
WINRT_END

WINRT_INTERFACE(IGattDeviceServicesResult, 0x171dd3ee, 0x016d, 0x419d, 0x83, 0x8a, 0x57, 0x6c, 0xf4, 0x75, 0xa3, 0xd8)
	WINRT_METHOD(Status, int *status)
	WINRT_SLOT(ProtocolError)
	WINRT_METHOD(Services, IVector_ **services)
WINRT_END

WINRT_INTERFACE(IGattDeviceService3, 0xb293a950, 0x0c53, 0x437c, 0xa9, 0xb3, 0x5c, 0x32, 0x10, 0xc6, 0xe5, 0x69)
	WINRT_SLOT(DeviceAccessInformation)
	WINRT_METHOD(Session, IGattSession **session)
	WINRT_SLOT(SharingMode)
	WINRT_SLOT(RequestAccessAsync)
	WINRT_SLOT(OpenAsync)
	WINRT_SLOT(GetCharacteristicsAsync)
	WINRT_METHOD(GetCharacteristicsWithCacheModeAsync, int cache, IAsyncOperation_ **result)
WINRT_END

WINRT_INTERFACE(IGattCharacteristicsResult, 0x1194945c, 0xb257, 0x4f3e, 0x9d, 0xb7, 0xf6, 0x8b, 0xc9, 0xa9, 0xae, 0xf2)
	WINRT_METHOD(Status, int *status)
	WINRT_SLOT(ProtocolError)
	WINRT_METHOD(Characteristics, IVector_ **characteristics)
WINRT_END

WINRT_INTERFACE(IGattCharacteristic, 0x59cb50c1, 0x5934, 0x4f68, 0xa1, 0x98, 0xeb, 0x86, 0x4f, 0xa4, 0x4e, 0x6b)
	WINRT_SLOT(GetDescriptors)
	WINRT_SLOT(CharacteristicProperties)
	WINRT_SLOT(ProtectionLevel)
	WINRT_SLOT(SetProtectionLevel)
	WINRT_SLOT(UserDescription)
	WINRT_METHOD(Uuid, GUID *uuid)
	WINRT_SLOT(AttributeHandle)
	WINRT_SLOT(PresentationFormats)
	WINRT_SLOT(ReadValueAsync)
	WINRT_SLOT(ReadValueWithCacheModeAsync)
	WINRT_SLOT(WriteValueAsync)
	WINRT_METHOD(WriteValueWithOptionAsync, IBuffer *value, int option, IAsyncOperation_ **status)
	WINRT_SLOT(ReadClientCharacteristicConfigurationDescriptorAsync)
	WINRT_METHOD(WriteClientCharacteristicConfigurationDescriptorAsync, int value, IAsyncOperation_ **status)
	WINRT_METHOD(ValueChanged, winrt_handler *handler, INT64 *token)
	WINRT_METHOD(RemoveValueChanged, INT64 token)
WINRT_END

WINRT_INTERFACE(IGattValueChangedEventArgs, 0xd21bdb54, 0x06e3, 0x4ed8, 0xa2, 0x63, 0xac, 0xfa, 0xc8, 0xba, 0x73, 0x13)
	WINRT_METHOD(CharacteristicValue, IBuffer **value)
WINRT_END

/* ---- a service of its own (the host's side; Windows 10 1703 and later) ---- */

WINRT_INTERFACE(IGattSubscribedClient, 0x736e9001, 0x15a4, 0x4ec2, 0x92, 0x48, 0xe3, 0xf2, 0x0d, 0x46, 0x3b, 0xe9)
	WINRT_METHOD(Session, IGattSession **session)
	WINRT_METHOD(MaxNotificationSize, UINT16 *bytes)
WINRT_END

WINRT_INTERFACE(IGattClientNotificationResult, 0x506d5599, 0x0112, 0x419a, 0x8e, 0x3b, 0xae, 0x21, 0xaf, 0xab, 0xd2, 0xc2)
	WINRT_SLOT(SubscribedClient)
	WINRT_METHOD(Status, int *status)
WINRT_END

WINRT_INTERFACE(IGattWriteRequest, 0xaeb6a9ed, 0xde2f, 0x4fc2, 0xa9, 0xa8, 0x94, 0xea, 0x78, 0x44, 0xf1, 0x3d)
	WINRT_METHOD(Value, IBuffer **value)
	WINRT_SLOT(Offset)
	WINRT_METHOD(Option, int *option)
	WINRT_SLOT(State)
	WINRT_SLOT(StateChanged)
	WINRT_SLOT(RemoveStateChanged)
	WINRT_METHOD0(Respond)
WINRT_END

WINRT_INTERFACE(IDeferral, 0xd6269732, 0x3b7f, 0x46a7, 0xb4, 0x0b, 0x4f, 0xdc, 0xa2, 0xa2, 0xc6, 0x93)
	WINRT_METHOD0(Complete)
WINRT_END

WINRT_INTERFACE(IGattWriteRequestedEventArgs, 0x2dec8bbe, 0xa73a, 0x471a, 0x94, 0xd5, 0x03, 0x7d, 0xea, 0xdd, 0x08, 0x06)
	WINRT_METHOD(Session, IGattSession **session)
	WINRT_METHOD(GetDeferral, IDeferral **deferral)
	WINRT_METHOD(GetRequestAsync, IAsyncOperation_ **request)
WINRT_END

WINRT_INTERFACE(IGattLocalCharacteristic, 0xaede376d, 0x5412, 0x4d74, 0x92, 0xa8, 0x8d, 0xeb, 0x85, 0x26, 0x82, 0x9c)
	WINRT_SLOT(Uuid)
	WINRT_SLOT(StaticValue)
	WINRT_SLOT(CharacteristicProperties)
	WINRT_SLOT(ReadProtectionLevel)
	WINRT_SLOT(WriteProtectionLevel)
	WINRT_SLOT(CreateDescriptorAsync)
	WINRT_SLOT(Descriptors)
	WINRT_SLOT(UserDescription)
	WINRT_SLOT(PresentationFormats)
	WINRT_METHOD(SubscribedClients, IVector_ **clients)
	WINRT_SLOT(SubscribedClientsChanged)
	WINRT_SLOT(RemoveSubscribedClientsChanged)
	WINRT_SLOT(ReadRequested)
	WINRT_SLOT(RemoveReadRequested)
	WINRT_METHOD(WriteRequested, winrt_handler *handler, INT64 *token)
	WINRT_METHOD(RemoveWriteRequested, INT64 token)
	WINRT_SLOT(NotifyValueAsync)
	WINRT_METHOD(NotifyValueForSubscribedClientAsync, IBuffer *value, IGattSubscribedClient *client, IAsyncOperation_ **result)
WINRT_END

WINRT_INTERFACE(IGattLocalCharacteristicResult, 0x7975de9b, 0x0170, 0x4397, 0x96, 0x66, 0x92, 0xf8, 0x63, 0xf1, 0x2e, 0xe6)
	WINRT_METHOD(Characteristic, IGattLocalCharacteristic **characteristic)
	WINRT_METHOD(Error, int *error)
WINRT_END

WINRT_INTERFACE(IGattLocalCharacteristicParameters, 0xfaf73db4, 0x4cff, 0x44c7, 0x84, 0x45, 0x04, 0x0e, 0x6e, 0xad, 0x00, 0x63)
	WINRT_METHOD(SetStaticValue, IBuffer *value)
	WINRT_SLOT(StaticValue)
	WINRT_METHOD(SetCharacteristicProperties, UINT32 properties)
	WINRT_SLOT(CharacteristicProperties)
	WINRT_METHOD(SetReadProtectionLevel, int level)
	WINRT_SLOT(ReadProtectionLevel)
	WINRT_METHOD(SetWriteProtectionLevel, int level)
WINRT_END

WINRT_INTERFACE(IGattLocalService, 0xf513e258, 0xf7f7, 0x4902, 0xb8, 0x03, 0x57, 0xfc, 0xc7, 0xd6, 0xfe, 0x83)
	WINRT_SLOT(Uuid)
	WINRT_METHOD(CreateCharacteristicAsync, GUID uuid, IGattLocalCharacteristicParameters *parameters, IAsyncOperation_ **result)
WINRT_END

WINRT_INTERFACE(IGattServiceProviderAdvertisingParameters, 0xe2ce31ab, 0x6315, 0x4c22, 0x9b, 0xd7, 0x78, 0x1d, 0xbc, 0x3d, 0x8d, 0x82)
	WINRT_METHOD(SetIsConnectable, winrt_bool on)
	WINRT_SLOT(IsConnectable)
	WINRT_METHOD(SetIsDiscoverable, winrt_bool on)
WINRT_END

/* Windows 10 2004 and later */
WINRT_INTERFACE(IGattServiceProviderAdvertisingParameters2, 0xff68468d, 0xca92, 0x4434, 0x97, 0x43, 0x0e, 0x90, 0x98, 0x8a, 0xd8, 0x79)
	WINRT_METHOD(SetServiceData, IBuffer *data)
WINRT_END

WINRT_INTERFACE(IGattServiceProvider, 0x7822b3cd, 0x2889, 0x4f86, 0xa0, 0x51, 0x3f, 0x0a, 0xed, 0x1c, 0x27, 0x60)
	WINRT_METHOD(Service, IGattLocalService **service)
	WINRT_METHOD(AdvertisementStatus, int *status)
	WINRT_SLOT(AdvertisementStatusChanged)
	WINRT_SLOT(RemoveAdvertisementStatusChanged)
	WINRT_SLOT(StartAdvertising)
	WINRT_METHOD(StartAdvertisingWithParameters, IGattServiceProviderAdvertisingParameters *parameters)
	WINRT_METHOD0(StopAdvertising)
WINRT_END

WINRT_INTERFACE(IGattServiceProviderResult, 0x764696d8, 0xc53e, 0x428c, 0x8a, 0x48, 0x67, 0xaf, 0xe0, 0x2c, 0x3a, 0xe6)
	WINRT_METHOD(Error, int *error)
	WINRT_METHOD(ServiceProvider, IGattServiceProvider **provider)
WINRT_END

WINRT_INTERFACE(IGattServiceProviderStatics, 0x31794063, 0x5256, 0x4054, 0xa4, 0xf4, 0x7b, 0xbe, 0x77, 0x55, 0xa5, 0x7e)
	WINRT_METHOD(CreateAsync, GUID uuid, IAsyncOperation_ **result)
WINRT_END

enum { WINRT_ASYNC_STARTED = 0, WINRT_ASYNC_COMPLETED, WINRT_ASYNC_CANCELED, WINRT_ASYNC_ERROR };
enum { WINRT_SCAN_ACTIVE = 1 };                                       /* BluetoothLEScanningMode: the scan responses too */
enum { WINRT_WATCHER_STARTED = 1, WINRT_WATCHER_ABORTED = 4 };        /* BluetoothLEAdvertisementWatcherStatus */
enum { WINRT_ADDRESS_PUBLIC = 0, WINRT_ADDRESS_RANDOM, WINRT_ADDRESS_UNSPECIFIED };   /* BluetoothAddressType */
enum { WINRT_UNCACHED = 1 };                                          /* BluetoothCacheMode */
enum { WINRT_GATT_SUCCESS = 0, WINRT_GATT_UNREACHABLE, WINRT_GATT_PROTOCOL_ERROR, WINRT_GATT_ACCESS_DENIED };   /* GattCommunicationStatus */
enum { WINRT_WRITE_WITH_RESPONSE = 0, WINRT_WRITE_WITHOUT_RESPONSE }; /* GattWriteOption */
enum { WINRT_CCCD_NONE = 0, WINRT_CCCD_NOTIFY };                      /* GattClientCharacteristicConfigurationDescriptorValue */
enum { WINRT_PROP_READ = 2, WINRT_PROP_WRITE_WITHOUT_RESPONSE = 4, WINRT_PROP_WRITE = 8, WINRT_PROP_NOTIFY = 16 };   /* GattCharacteristicProperties */
/* GattServiceProviderAdvertisementStatus (the last: on the air without the service data) */
enum { WINRT_ADVERT_STARTED = 2, WINRT_ADVERT_ABORTED, WINRT_ADVERT_STARTED_IN_PART };
enum { WINRT_AD_SERVICE_DATA_128 = 0x21 };                            /* an advertisement's data section: a 128-bit UUID and bytes */

#endif
