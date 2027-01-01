/* bt_apple.m — Bluetooth for netplay on iOS and macOS: CoreBluetooth's LE (iOS 11 / macOS 10.13 and later).
 *
 * iOS gives applications no classic Bluetooth: the way is LE. The host publishes an L2CAP channel (the system picks its
 * PSM) and serves the game's service: PSM (read, u16 little-endian), RX (written by the guest) and TX (notified to it);
 * it advertises the service and the player's name. The joining device scans for the service (no pairing: the list is what
 * answers nearby), connects, reads PSM and opens the channel; a channel that does not open (or a PSM of 0: a Windows host,
 * an older Android) makes the two characteristics the stream (the GATT stream: TX's notifications in, RX's writes without
 * response out). The channel's streams, scheduled on the main run loop (SDL pumps it), or the characteristics' callbacks
 * feed a pipe (bust_stream_pipe). Built with BUST_APPLE_BT. The system ends a program that reaches for Bluetooth with no
 * NSBluetoothAlwaysUsageDescription in its bundle's Info.plist: one without (the program run outside its .app) has none. .claude/docs/engine/NETPLAY.md "Bluetooth".
 */
#include "bt.h"

#if BUST_BT_APPLE

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <string.h>

#include "stream_link.h"

typedef enum { WAY_NONE = 0, WAY_CHANNEL, WAY_GATT_HOST, WAY_GATT_GUEST } bt_way;

@interface BustBT : NSObject <CBCentralManagerDelegate, CBPeripheralManagerDelegate, CBPeripheralDelegate, NSStreamDelegate>
@property(strong) CBCentralManager *central;
@property(strong) CBPeripheralManager *peripheral;
@property(strong) NSMutableDictionary<NSString *, CBPeripheral *> *found;
@property(strong) NSMutableDictionary<NSString *, NSString *> *names;
@property(strong) NSMutableDictionary<NSString *, NSNumber *> *rssi;
@property(strong) NSMutableDictionary<NSString *, NSDate *> *seen;
@property(strong) CBPeripheral *target;
@property(strong) CBCharacteristic *remoteRx, *remoteTx;
@property(strong) CBMutableCharacteristic *localTx;
@property(strong) CBCentral *subscriber;
@property(strong) CBL2CAPChannel *channel;
@property(strong) NSMutableData *in;
@property(strong) NSMutableData *out;
@property(copy) NSString *hostName;
@property(assign) CBL2CAPPSM psm;
@property(assign) bt_way way;            /* the connection the game has */
@property(assign) bt_way readyWay;       /* one made, not yet taken */
@property(strong) CBL2CAPChannel *readyChannel;
@property(assign) BOOL hosting, joining, scanning, failed, closed;
@property(copy) NSString *error;
@property(copy) NSString *readyWhat;
@end

static CBUUID *game_uuid(void) { return [CBUUID UUIDWithString:@BUST_BT_UUID]; }
static CBUUID *psm_uuid(void) { return [CBUUID UUIDWithString:@BUST_BT_PSM_UUID]; }
static CBUUID *rx_uuid(void) { return [CBUUID UUIDWithString:@BUST_BT_RX_UUID]; }
static CBUUID *tx_uuid(void) { return [CBUUID UUIDWithString:@BUST_BT_TX_UUID]; }

@implementation BustBT

- (instancetype)init
{
	if ((self = [super init])) {
		_found = [NSMutableDictionary dictionary];
		_names = [NSMutableDictionary dictionary];
		_rssi = [NSMutableDictionary dictionary];
		_seen = [NSMutableDictionary dictionary];
		_in = [NSMutableData data];
		_out = [NSMutableData data];
		_central = [[CBCentralManager alloc] initWithDelegate:self queue:nil options:@{ CBCentralManagerOptionShowPowerAlertKey: @NO }];
	}
	return self;
}

/* ---- the guest's side ---- */

- (void)scan
{
	if (self.scanning && self.central.state == CBManagerStatePoweredOn) {
		[self.central scanForPeripheralsWithServices:@[ game_uuid() ] options:@{ CBCentralManagerScanOptionAllowDuplicatesKey: @YES }];
	}
}

- (void)centralManagerDidUpdateState:(CBCentralManager *)c
{
	[self scan];
}

- (void)centralManager:(CBCentralManager *)c didDiscoverPeripheral:(CBPeripheral *)p advertisementData:(NSDictionary *)ad RSSI:(NSNumber *)rssi
{
	NSString *const key = p.identifier.UUIDString;
	self.found[key] = p;
	NSDictionary *const sd = ad[CBAdvertisementDataServiceDataKey];
	NSData *const named = sd[game_uuid()];
	NSString *name = named.length ? [[NSString alloc] initWithData:named encoding:NSUTF8StringEncoding] : nil;
	name = name ?: ad[CBAdvertisementDataLocalNameKey] ?: p.name;
	if (name || !self.names[key]) {
		self.names[key] = name ?: key;
	}
	self.rssi[key] = rssi;
	self.seen[key] = [NSDate date];
}

- (void)centralManager:(CBCentralManager *)c didConnectPeripheral:(CBPeripheral *)p
{
	p.delegate = self;
	[p discoverServices:@[ game_uuid() ]];
}

- (void)centralManager:(CBCentralManager *)c didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)e
{
	self.error = e.localizedDescription ?: @"the device does not answer";
	self.failed = YES;
}

- (void)centralManager:(CBCentralManager *)c didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)e
{
	if (self.way == WAY_GATT_GUEST || self.way == WAY_CHANNEL) {
		self.closed = YES;
	} else if (self.joining) {
		self.error = @"the device went";
		self.failed = YES;
	}
}

- (void)peripheral:(CBPeripheral *)p didDiscoverServices:(NSError *)e
{
	for (CBService *s in p.services) {
		if ([s.UUID isEqual:game_uuid()]) {
			[p discoverCharacteristics:@[ psm_uuid(), rx_uuid(), tx_uuid() ] forService:s];
			return;
		}
	}
	self.error = @"the device offers no game";
	self.failed = YES;
}

- (void)gattStream:(CBPeripheral *)p
{
	if (!self.remoteRx || !self.remoteTx) {
		self.error = @"the device's game has no way in";
		self.failed = YES;
		return;
	}
	[self.in setLength:0];
	[p setNotifyValue:YES forCharacteristic:self.remoteTx];
}

- (void)peripheral:(CBPeripheral *)p didDiscoverCharacteristicsForService:(CBService *)s error:(NSError *)e
{
	CBCharacteristic *psm = nil;
	self.remoteRx = self.remoteTx = nil;
	for (CBCharacteristic *k in s.characteristics) {
		if ([k.UUID isEqual:psm_uuid()]) {
			psm = k;
		} else if ([k.UUID isEqual:rx_uuid()]) {
			self.remoteRx = k;
		} else if ([k.UUID isEqual:tx_uuid()]) {
			self.remoteTx = k;
		}
	}
	if (psm) {
		[p readValueForCharacteristic:psm];
	} else {
		[self gattStream:p];
	}
}

- (void)peripheral:(CBPeripheral *)p didUpdateValueForCharacteristic:(CBCharacteristic *)k error:(NSError *)e
{
	if ([k.UUID isEqual:tx_uuid()]) {   /* the GATT stream's bytes */
		if (k.value.length) {
			[self.in appendData:k.value];
		}
		return;
	}
	u8 const *const b = k.value.bytes;
	CBL2CAPPSM const psm = !e && k.value.length >= 2 ? (CBL2CAPPSM)(b[0] | b[1] << 8) : 0;
	if (psm) {
		[p openL2CAPChannel:psm];
	} else {
		[self gattStream:p];
	}
}

- (void)peripheral:(CBPeripheral *)p didOpenL2CAPChannel:(CBL2CAPChannel *)ch error:(NSError *)e
{
	if (e || !ch) {
		[self gattStream:p];   /* no channel: the characteristics instead */
		return;
	}
	self.readyWhat = [NSString stringWithFormat:@"Bluetooth LE %@", self.names[p.identifier.UUIDString] ?: @"?"];
	self.readyChannel = ch;
	self.readyWay = WAY_CHANNEL;
}

- (void)peripheral:(CBPeripheral *)p didUpdateNotificationStateForCharacteristic:(CBCharacteristic *)k error:(NSError *)e
{
	if (![k.UUID isEqual:tx_uuid()]) {
		return;
	}
	if (e || !k.isNotifying) {
		self.error = e.localizedDescription ?: @"the device's GATT stream did not open";
		self.failed = YES;
		return;
	}
	self.readyWhat = [NSString stringWithFormat:@"Bluetooth LE %@ (GATT)", self.names[p.identifier.UUIDString] ?: @"?"];
	self.readyWay = WAY_GATT_GUEST;
}

- (void)peripheralIsReadyToSendWriteWithoutResponse:(CBPeripheral *)p
{
	[self flush];
}

/* ---- the host's side ---- */

- (void)publish
{
	if (self.hosting && self.peripheral.state == CBManagerStatePoweredOn) {
		[self.peripheral publishL2CAPChannelWithEncryption:NO];
	}
}

- (void)peripheralManagerDidUpdateState:(CBPeripheralManager *)pm
{
	[self publish];
}

- (void)peripheralManager:(CBPeripheralManager *)pm didPublishL2CAPChannel:(CBL2CAPPSM)psm error:(NSError *)e
{
	self.psm = e ? 0 : psm;   /* no channel: the GATT stream alone */
	u8 const b[2] = { (u8)self.psm, (u8)(self.psm >> 8) };
	CBMutableCharacteristic *const k = [[CBMutableCharacteristic alloc] initWithType:psm_uuid() properties:CBCharacteristicPropertyRead
		value:[NSData dataWithBytes:b length:2] permissions:CBAttributePermissionsReadable];
	CBMutableCharacteristic *const rx = [[CBMutableCharacteristic alloc] initWithType:rx_uuid()
		properties:CBCharacteristicPropertyWrite | CBCharacteristicPropertyWriteWithoutResponse value:nil permissions:CBAttributePermissionsWriteable];
	self.localTx = [[CBMutableCharacteristic alloc] initWithType:tx_uuid() properties:CBCharacteristicPropertyNotify value:nil
		permissions:CBAttributePermissionsReadable];
	CBMutableService *const s = [[CBMutableService alloc] initWithType:game_uuid() primary:YES];
	s.characteristics = @[ k, rx, self.localTx ];
	[pm addService:s];
}

- (void)peripheralManager:(CBPeripheralManager *)pm didAddService:(CBService *)s error:(NSError *)e
{
	if (!e && self.hosting) {
		[pm startAdvertising:@{ CBAdvertisementDataServiceUUIDsKey: @[ game_uuid() ], CBAdvertisementDataLocalNameKey: self.hostName ?: @"PLAYER" }];
	}
}

- (void)peripheralManager:(CBPeripheralManager *)pm didOpenL2CAPChannel:(CBL2CAPChannel *)ch error:(NSError *)e
{
	if (!e && ch && self.hosting && self.readyWay == WAY_NONE) {
		self.readyWhat = @"Bluetooth LE";
		self.readyChannel = ch;
		self.readyWay = WAY_CHANNEL;
	}
}

- (void)peripheralManager:(CBPeripheralManager *)pm central:(CBCentral *)c didSubscribeToCharacteristic:(CBCharacteristic *)k
{
	if ([k.UUID isEqual:tx_uuid()] && self.hosting && self.readyWay == WAY_NONE && !self.subscriber) {
		self.subscriber = c;
		[self.in setLength:0];
		self.readyWhat = @"Bluetooth LE (GATT)";
		self.readyWay = WAY_GATT_HOST;
	}
}

- (void)peripheralManager:(CBPeripheralManager *)pm central:(CBCentral *)c didUnsubscribeFromCharacteristic:(CBCharacteristic *)k
{
	if ([c.identifier isEqual:self.subscriber.identifier]) {
		self.closed = YES;
	}
}

- (void)peripheralManager:(CBPeripheralManager *)pm didReceiveWriteRequests:(NSArray<CBATTRequest *> *)requests
{
	for (CBATTRequest *r in requests) {
		if ([r.characteristic.UUID isEqual:rx_uuid()] && [r.central.identifier isEqual:self.subscriber.identifier] && r.value.length) {
			[self.in appendData:r.value];
		}
	}
	[pm respondToRequest:requests.firstObject withResult:CBATTErrorSuccess];
}

- (void)peripheralManagerIsReadyToUpdateSubscribers:(CBPeripheralManager *)pm
{
	[self flush];
}

/* ---- the connection's bytes ---- */

- (void)stream:(NSStream *)st handleEvent:(NSStreamEvent)ev
{
	if (ev & NSStreamEventHasBytesAvailable) {
		u8 buf[4096];
		NSInteger n;
		while ([(NSInputStream *)st hasBytesAvailable] && (n = [(NSInputStream *)st read:buf maxLength:sizeof(buf)]) > 0) {
			[self.in appendBytes:buf length:(NSUInteger)n];
		}
	}
	if (ev & NSStreamEventHasSpaceAvailable) {
		[self flush];
	}
	if (ev & (NSStreamEventErrorOccurred | NSStreamEventEndEncountered)) {
		self.closed = YES;
	}
}

/* What is queued goes as far as the way takes it now; the rest at its next "ready" callback. */
- (void)flush
{
	while (self.out.length > 0) {
		NSUInteger sent = 0;
		if (self.way == WAY_CHANNEL) {
			NSOutputStream *const os = self.channel.outputStream;
			if (!os.hasSpaceAvailable) {
				return;
			}
			NSInteger const n = [os write:self.out.bytes maxLength:self.out.length];
			if (n <= 0) {
				return;
			}
			sent = (NSUInteger)n;
		} else if (self.way == WAY_GATT_HOST) {
			NSUInteger const max = self.subscriber.maximumUpdateValueLength ?: 20;
			NSUInteger const n = self.out.length < max ? self.out.length : max;
			NSData *const chunk = [self.out subdataWithRange:NSMakeRange(0, n)];
			if (![self.peripheral updateValue:chunk forCharacteristic:self.localTx onSubscribedCentrals:@[ self.subscriber ]]) {
				return;   /* the queue is full: peripheralManagerIsReadyToUpdateSubscribers */
			}
			sent = n;
		} else if (self.way == WAY_GATT_GUEST) {
			if (!self.target.canSendWriteWithoutResponse) {
				return;   /* peripheralIsReadyToSendWriteWithoutResponse */
			}
			NSUInteger const max = [self.target maximumWriteValueLengthForType:CBCharacteristicWriteWithoutResponse] ?: 20;
			NSUInteger const n = self.out.length < max ? self.out.length : max;
			[self.target writeValue:[self.out subdataWithRange:NSMakeRange(0, n)] forCharacteristic:self.remoteRx type:CBCharacteristicWriteWithoutResponse];
			sent = n;
		} else {
			return;
		}
		[self.out replaceBytesInRange:NSMakeRange(0, sent) withBytes:NULL length:0];
	}
}

- (void)take
{
	self.way = self.readyWay;
	self.readyWay = WAY_NONE;
	self.closed = NO;
	[self.out setLength:0];
	if (self.way == WAY_CHANNEL) {   /* the GATT stream's first bytes may have come before this */
		[self.in setLength:0];
		self.channel = self.readyChannel;
		self.readyChannel = nil;
		for (NSStream *st in @[ self.channel.inputStream, self.channel.outputStream ]) {
			st.delegate = self;
			[st scheduleInRunLoop:[NSRunLoop mainRunLoop] forMode:NSDefaultRunLoopMode];
			[st open];
		}
	}
}

- (void)drop
{
	if (self.way == WAY_CHANNEL && self.channel) {
		for (NSStream *st in @[ self.channel.inputStream, self.channel.outputStream ]) {
			[st close];
			[st removeFromRunLoop:[NSRunLoop mainRunLoop] forMode:NSDefaultRunLoopMode];
		}
	}
	if (self.way == WAY_GATT_GUEST || self.way == WAY_CHANNEL) {
		if (self.target) {
			[self.central cancelPeripheralConnection:self.target];
		}
		self.target = nil;
	}
	if (self.way == WAY_GATT_HOST) {
		self.subscriber = nil;
		if (!self.hosting) {
			[self.peripheral removeAllServices];
		}
	}
	self.channel = nil;
	self.way = WAY_NONE;
}

@end

static BustBT *B;

/* The bundle says what Bluetooth is for (the head's comment). */
static bool allowed_to_ask(void) { return [[NSBundle mainBundle] objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"] != nil; }

static BustBT *bt(void)
{
	if (!B) {
		B = [[BustBT alloc] init];
	}
	return B;
}

bool bust_bt_permitted(void) { return true; }   /* nothing asked here before a host or a search */

bust_bt_state bust_bt_state_now(void)
{
	if (!allowed_to_ask()) {
		return BUST_BT_ABSENT;
	}
	switch (bt().central.state) {
	case CBManagerStatePoweredOn: return BUST_BT_READY;
	case CBManagerStateUnsupported: return BUST_BT_ABSENT;
	case CBManagerStateUnknown: case CBManagerStateResetting: case CBManagerStateUnauthorized: case CBManagerStatePoweredOff: default:
		return BUST_BT_OFF;
	}
}

char const *bust_bt_backend(void) { return "CoreBluetooth (LE L2CAP, GATT)"; }

bool bust_bt_scan_start(char *const why, int const cap)
{
	if (!allowed_to_ask()) {
		snprintf(why, (size_t)cap, "no Bluetooth outside the application's bundle");
		return false;
	}
	BustBT *const b = bt();
	if (b.central.state != CBManagerStatePoweredOn) {
		snprintf(why, (size_t)cap, "Bluetooth is off");
		return false;
	}
	[b.found removeAllObjects];
	[b.names removeAllObjects];
	[b.rssi removeAllObjects];
	[b.seen removeAllObjects];
	b.scanning = YES;
	[b scan];
	return true;
}

int bust_bt_nearby(bust_bt_device *const out, int const max)
{
	if (!B) {
		return 0;
	}
	BustBT *const b = bt();
	bust_bt_device list[BUST_BT_DEVICES];
	int n = 0;
	for (NSString *key in b.found) {
		NSDate *const at = b.seen[key];
		if (!at || -at.timeIntervalSinceNow > (double)BUST_BT_GONE_US / 1e6) {
			continue;
		}
		bust_bt_device d;
		memset(&d, 0, sizeof(d));
		snprintf(d.name, sizeof(d.name), "%s", [b.names[key] UTF8String] ?: "?");
		snprintf(d.id, sizeof(d.id), "%s", key.UTF8String);
		d.le = true;
		d.rssi = (s16)b.rssi[key].intValue;
		d.seen_us = 1;
		n = bust_bt_list_heard(list, n, BUST_BT_DEVICES, &d);
	}
	int const k = n < max ? n : max;
	memcpy(out, list, sizeof(out[0]) * (size_t)k);
	return k;
}

void bust_bt_scan_stop(void)
{
	if (!B) {
		return;
	}
	BustBT *const b = bt();
	b.scanning = NO;
	[b.central stopScan];
}

bool bust_bt_host_start(char const *const name, char *const why, int const cap)
{
	if (!allowed_to_ask()) {
		snprintf(why, (size_t)cap, "no Bluetooth outside the application's bundle");
		return false;
	}
	BustBT *const b = bt();
	b.hosting = YES;
	b.failed = NO;
	b.readyWay = WAY_NONE;
	b.subscriber = nil;
	b.hostName = [NSString stringWithUTF8String:name && name[0] ? name : "PLAYER"] ?: @"PLAYER";
	if (!b.peripheral) {
		b.peripheral = [[CBPeripheralManager alloc] initWithDelegate:b queue:nil];   /* publishes once powered on */
	} else {
		[b publish];
	}
	return true;
}

static int pipe_write(void *const user, u8 const *const bytes, int const len)
{
	(void)user;
	if (bt().closed) {
		return -1;
	}
	[bt().out appendBytes:bytes length:(NSUInteger)len];
	[bt() flush];
	return len;
}

static int pipe_read(void *const user, u8 *const bytes, int const cap)
{
	(void)user;
	NSMutableData *const in = bt().in;
	if (in.length == 0) {
		return bt().closed ? -1 : 0;
	}
	int const n = (int)(in.length < (NSUInteger)cap ? in.length : (NSUInteger)cap);
	memcpy(bytes, in.bytes, (size_t)n);
	[in replaceBytesInRange:NSMakeRange(0, (NSUInteger)n) withBytes:NULL length:0];
	return n;
}

static void pipe_close(void *const user)
{
	(void)user;
	[bt() drop];
}

static bust_link *take(void)
{
	BustBT *const b = bt();
	if (b.readyWay == WAY_NONE) {
		return NULL;
	}
	[b take];
	bust_stream_pipe const p = { NULL, pipe_write, pipe_read, pipe_close };
	return bust_stream_link_pipe(&p, b.readyWhat.UTF8String ?: "Bluetooth LE");
}

bust_link *bust_bt_host_accept(void) { return B && B.hosting ? take() : NULL; }

void bust_bt_host_stop(void)
{
	if (!B) {
		return;
	}
	BustBT *const b = bt();
	b.hosting = NO;
	if (b.peripheral) {
		[b.peripheral stopAdvertising];
		if (b.way != WAY_GATT_HOST) {
			[b.peripheral removeAllServices];   /* a GATT stream under way keeps the service until it closes */
		}
		if (b.psm) {
			[b.peripheral unpublishL2CAPChannel:b.psm];
			b.psm = 0;
		}
	}
}

bust_link *bust_bt_connect(bust_bt_device const *const d, bool *const done, char *const why, int const cap)
{
	*done = false;
	BustBT *const b = bt();   /* there since the search */
	if (!b.joining) {
		CBPeripheral *const p = b.found[[NSString stringWithUTF8String:d->id]];
		if (!p) {
			*done = true;
			snprintf(why, (size_t)cap, "the device is gone");
			return NULL;
		}
		b.joining = YES;
		b.failed = NO;
		b.readyWay = WAY_NONE;
		b.target = p;
		[b.central stopScan];
		[b.central connectPeripheral:p options:nil];
		return NULL;
	}
	bust_link *const l = take();
	if (l || b.failed) {
		b.joining = NO;
		*done = true;
		if (!l) {
			snprintf(why, (size_t)cap, "%s", b.error.UTF8String ?: "the device does not answer");
			[b.central cancelPeripheralConnection:b.target];
			b.target = nil;
		}
	}
	return l;
}

void bust_bt_connect_cancel(void)
{
	if (!B) {
		return;
	}
	BustBT *const b = bt();
	if (b.target && b.way == WAY_NONE) {
		[b.central cancelPeripheralConnection:b.target];
		b.target = nil;
	}
	b.joining = NO;
}

#endif
