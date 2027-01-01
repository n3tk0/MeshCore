// MeshCoreBle: Bluetooth LE for the MeshCore Windows program, on the Windows Bluetooth API (WinRT).
//
// One JSON object per line. Requests on stdin: {"id":1,"op":"connect","address":"AA:BB:CC:DD:EE:FF"}.
// Replies on stdout: {"id":1,"ok":true,...} or {"id":1,"ok":false,"error":"..."}.
// Events on stdout (no id): {"ev":"adv",...}, {"ev":"notify",...}, {"ev":"disconnected","address":...}.
// Data is base64. Requests run at the same time; replies may come in another order (match them by id).
//
// ops: hello | scan {ms} | connect {address, timeoutMs} | has {address, service, char} | read | write {data, response}
//      | subscribe | fast {address} | disconnect {address} | pair {address, pin} | unpair {address} | paired {address}
// The program ends when stdin closes (the Kotlin program quit), closing every link.

using System.Collections.Concurrent;
using System.Text;
using System.Text.Json.Nodes;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.Advertisement;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Devices.Enumeration;
using Windows.Foundation.Metadata;
using Windows.Storage.Streams;

namespace MeshCoreBle;

static class Program
{
    const int Version = 1;
    static readonly object OutLock = new();
    static readonly ConcurrentDictionary<ulong, Link> Links = new();
    static TextWriter Out = Console.Out;
    // connect, disconnect, pair and unpair of one address run one after another (a disconnect still running
    // must not tear down the next connect, e.g. companion -> its bootloader on the same address)
    static readonly ConcurrentDictionary<ulong, SemaphoreSlim> Gates = new();
    static readonly HashSet<string> Serialized = new() { "connect", "disconnect", "pair", "unpair" };

    static async Task Main()
    {
        LogCrashes();
        var stdout = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true };
        Out = stdout;
        var stdin = new StreamReader(Console.OpenStandardInput(), new UTF8Encoding(false));
        var running = new List<Task>();
        string? line;
        while ((line = await stdin.ReadLineAsync()) != null)
        {
            if (line.Length == 0) continue;
            JsonObject req;
            try { req = JsonNode.Parse(line)!.AsObject(); }
            catch (Exception e) { Emit(new JsonObject { ["ev"] = "error", ["error"] = "bad request: " + e.Message }); continue; }
            running.RemoveAll(t => t.IsCompleted);
            running.Add(Task.Run(() => Handle(req)));
        }
        foreach (var l in Links.Values) l.Dispose();
    }

    static void LogCrashes()
    {
        AppDomain.CurrentDomain.UnhandledException += (_, e) => Console.Error.WriteLine($"{DateTime.Now:HH:mm:ss} crash: {e.ExceptionObject}");
        TaskScheduler.UnobservedTaskException += (_, e) => Console.Error.WriteLine($"{DateTime.Now:HH:mm:ss} task: {e.Exception}");
    }

    static void Emit(JsonObject o)
    {
        var s = o.ToJsonString();
        lock (OutLock) Out.WriteLine(s);
    }

    static async Task Handle(JsonObject req)
    {
        var id = req["id"]?.GetValue<long>() ?? 0;
        var op = req["op"]?.GetValue<string>() ?? "";
        SemaphoreSlim? gate = null;
        try
        {
            if (Serialized.Contains(op))
            {
                gate = Gates.GetOrAdd(Addr(Str(req, "address")), _ => new SemaphoreSlim(1, 1));
                await gate.WaitAsync();
            }
            var reply = await Run(op, req, id) ?? new JsonObject();
            reply["id"] = id;
            reply["ok"] = true;
            Emit(reply);
        }
        catch (Exception e)
        {
            Console.Error.WriteLine($"{DateTime.Now:HH:mm:ss} {op} failed: {e}");
            Emit(new JsonObject { ["id"] = id, ["ok"] = false, ["error"] = e.Message });
        }
        finally
        {
            gate?.Release();
        }
    }

    static string Str(JsonObject r, string k) => r[k]?.GetValue<string>() ?? throw new ArgumentException("missing " + k);

    static async Task<JsonObject?> Run(string op, JsonObject r, long id)
    {
        switch (op)
        {
            case "hello":
            {
                var adapter = await BluetoothAdapter.GetDefaultAsync();
                return new JsonObject
                {
                    ["version"] = Version,
                    ["adapter"] = adapter != null && adapter.IsLowEnergySupported,
                    ["central"] = adapter?.IsCentralRoleSupported ?? false,
                    ["fast"] = FastSupported(),
                };
            }
            case "scan": await Scan(r["ms"]?.GetValue<int>() ?? 5000, id); return null;
            case "connect":
            {
                var addr = Addr(Str(r, "address"));
                var timeout = r["timeoutMs"]?.GetValue<int>() ?? 20000;
                if (Links.TryRemove(addr, out var old)) old.Dispose();
                var link = await Link.Open(addr, timeout);
                Links[addr] = link;
                return new JsonObject { ["mtu"] = link.Mtu };
            }
            case "has": return new JsonObject { ["has"] = LinkOf(r).Find(Str(r, "service"), Str(r, "char")) != null };
            case "read":
            {
                var c = LinkOf(r).Char(Str(r, "service"), Str(r, "char"));
                var res = await c.ReadValueAsync(BluetoothCacheMode.Uncached);
                if (res.Status != GattCommunicationStatus.Success) throw new Exception("read failed: " + Status(res.Status, res.ProtocolError));
                return new JsonObject { ["data"] = Convert.ToBase64String(Bytes(res.Value)) };
            }
            case "write":
            {
                var link = LinkOf(r);
                var c = link.Char(Str(r, "service"), Str(r, "char"));
                var data = Convert.FromBase64String(Str(r, "data"));
                var withResponse = r["response"]?.GetValue<bool>() ?? true;
                // without response only where the device offers it (older ESP32 companions offer only a write with response)
                if (!c.CharacteristicProperties.HasFlag(GattCharacteristicProperties.WriteWithoutResponse)) withResponse = true;
                var opt = withResponse ? GattWriteOption.WriteWithResponse : GattWriteOption.WriteWithoutResponse;
                var res = await c.WriteValueWithResultAsync(Buffer(data), opt);
                if (res.Status != GattCommunicationStatus.Success) throw new Exception("write failed: " + Status(res.Status, res.ProtocolError));
                return null;
            }
            case "subscribe": await LinkOf(r).Subscribe(Str(r, "service"), Str(r, "char")); return null;
            case "fast": return new JsonObject { ["fast"] = LinkOf(r).RequestFast() };
            case "disconnect":
            {
                if (Links.TryRemove(Addr(Str(r, "address")), out var l)) l.Dispose();
                return null;
            }
            case "pair": return new JsonObject { ["paired"] = await Pair(Addr(Str(r, "address")), r["pin"]?.GetValue<string>() ?? "") };
            case "unpair":
            {
                var di = await Info(Addr(Str(r, "address")));
                if (di != null && di.Pairing.IsPaired) await di.Pairing.UnpairAsync();
                return null;
            }
            case "paired":
            {
                var di = await Info(Addr(Str(r, "address")));
                return new JsonObject { ["paired"] = di?.Pairing.IsPaired ?? false };
            }
            default: throw new ArgumentException("unknown op " + op);
        }
    }

    static Link LinkOf(JsonObject r) =>
        Links.TryGetValue(Addr(Str(r, "address")), out var l) ? l : throw new Exception("not connected");

    // ---- scan ----

    static async Task Scan(int ms, long id)
    {
        var w = new BluetoothLEAdvertisementWatcher { ScanningMode = BluetoothLEScanningMode.Active };
        var names = new ConcurrentDictionary<ulong, string>();   // the name often comes only in the scan response
        w.Received += (_, a) =>
        {
            var name = a.Advertisement.LocalName ?? "";
            if (name.Length > 0) names[a.BluetoothAddress] = name;
            else names.TryGetValue(a.BluetoothAddress, out name!);
            var services = new JsonArray();
            foreach (var u in a.Advertisement.ServiceUuids) services.Add((JsonNode)JsonValue.Create(u.ToString("D").ToLowerInvariant()));
            Emit(new JsonObject
            {
                ["ev"] = "adv", ["scan"] = id, ["address"] = AddrText(a.BluetoothAddress),
                ["name"] = name ?? "", ["rssi"] = (int)a.RawSignalStrengthInDBm, ["services"] = services,
            });
        };
        var stopped = new TaskCompletionSource<BluetoothError>();
        w.Stopped += (_, e) => stopped.TrySetResult(e.Error);
        w.Start();
        var done = await Task.WhenAny(Task.Delay(ms), stopped.Task);
        if (done == stopped.Task && stopped.Task.Result != BluetoothError.Success)
            throw new Exception("scan stopped: " + stopped.Task.Result + " (is Bluetooth on?)");
        w.Stop();
    }

    // ---- pairing ----

    static async Task<DeviceInformation?> Info(ulong addr)
    {
        using var dev = await BluetoothLEDevice.FromBluetoothAddressAsync(addr);
        if (dev == null) return null;
        return await DeviceInformation.CreateFromIdAsync(dev.DeviceId);
    }

    static async Task<bool> Pair(ulong addr, string pin)
    {
        var di = await Info(addr) ?? throw new Exception("device not found");
        if (di.Pairing.IsPaired) return true;
        var custom = di.Pairing.Custom;
        custom.PairingRequested += (_, a) =>
        {
            // the companion shows a PIN and we type it (passkey entry); other kinds only need a yes
            if (a.PairingKind == DevicePairingKinds.ProvidePin) a.Accept(pin);
            else a.Accept();
        };
        var res = await custom.PairAsync(
            DevicePairingKinds.ProvidePin | DevicePairingKinds.ConfirmOnly | DevicePairingKinds.ConfirmPinMatch | DevicePairingKinds.DisplayPin,
            // Default: the device decides (the companion asks for its PIN); forcing authentication fails on
            // boards that only offer Just Works
            DevicePairingProtectionLevel.Default);
        return res.Status == DevicePairingResultStatus.Paired || res.Status == DevicePairingResultStatus.AlreadyPaired
            ? true
            : throw new Exception("pairing failed: " + res.Status);
    }

    // ---- helpers ----

    static bool FastSupported() =>
        ApiInformation.IsTypePresent("Windows.Devices.Bluetooth.BluetoothLEPreferredConnectionParameters");

    public static ulong Addr(string s) => Convert.ToUInt64(s.Replace(":", "").Replace("-", ""), 16);

    public static string AddrText(ulong a) =>
        string.Join(":", Enumerable.Range(0, 6).Select(i => ((a >> (8 * (5 - i))) & 0xff).ToString("X2")));

    public static byte[] Bytes(IBuffer b)
    {
        var data = new byte[b.Length];
        using var r = DataReader.FromBuffer(b);
        r.ReadBytes(data);
        return data;
    }

    static IBuffer Buffer(byte[] data)
    {
        using var w = new DataWriter();
        w.WriteBytes(data);
        return w.DetachBuffer();
    }

    public static string Status(GattCommunicationStatus s, byte? protocolError) =>
        protocolError is byte p ? $"{s} (ATT 0x{p:X2})" : s.ToString();

    public static void Disconnected(ulong addr, Link link)
    {
        if (Links.TryGetValue(addr, out var l) && ReferenceEquals(l, link))
        {
            Links.TryRemove(addr, out _);
            link.Dispose();
            Emit(new JsonObject { ["ev"] = "disconnected", ["address"] = AddrText(addr) });
        }
    }

    public static void Notified(ulong addr, string ch, byte[] data) =>
        Emit(new JsonObject { ["ev"] = "notify", ["address"] = AddrText(addr), ["char"] = ch, ["data"] = Convert.ToBase64String(data) });
}

/** One connected device: its services read afresh (no cache), a GATT session kept open. */
sealed class Link : IDisposable
{
    readonly ulong addr;
    readonly BluetoothLEDevice dev;
    readonly GattSession session;
    readonly List<GattDeviceService> services = new();
    readonly Dictionary<string, GattCharacteristic> chars = new();
    object? fastRequest;   // kept alive: dropping it cancels the faster connection
    bool disposed;

    public int Mtu => session.MaxPduSize;

    Link(ulong addr, BluetoothLEDevice dev, GattSession session) { this.addr = addr; this.dev = dev; this.session = session; }

    public static async Task<Link> Open(ulong addr, int timeoutMs)
    {
        var dev = await BluetoothLEDevice.FromBluetoothAddressAsync(addr)
            ?? throw new Exception("device not found (is it on and near?)");
        GattSession? session = null;
        try
        {
            session = await GattSession.FromDeviceIdAsync(dev.BluetoothDeviceId);
            session.MaintainConnection = true;
            var link = new Link(addr, dev, session);
            using var cts = new CancellationTokenSource(timeoutMs);
            try
            {
                await link.Discover(cts.Token);
            }
            catch (OperationCanceledException)
            {
                throw new Exception($"the device did not answer in {timeoutMs / 1000} s (if Windows has it paired, remove the pairing and pair again)");
            }
            dev.ConnectionStatusChanged += (d, _) =>
            {
                if (d.ConnectionStatus == BluetoothConnectionStatus.Disconnected) Program.Disconnected(addr, link);
            };
            return link;
        }
        catch
        {
            session?.Dispose();
            dev.Dispose();
            throw;
        }
    }

    async Task Discover(CancellationToken ct)
    {
        // Uncached: a bootloader on the app's address must not get the app's handles (GATT INVALID HANDLE)
        GattDeviceServicesResult res;
        var tries = 0;
        while (true)
        {
            res = await dev.GetGattServicesAsync(BluetoothCacheMode.Uncached).AsTask(ct);
            if (res.Status == GattCommunicationStatus.Success) break;
            if (++tries >= 3) throw new Exception("no connection: " + Program.Status(res.Status, res.ProtocolError));
            await Task.Delay(500, ct);
        }
        foreach (var s in res.Services)
        {
            services.Add(s);
            // Generic Access / Generic Attribute: never used here, and Windows is known to stall on them
            if (s.Uuid == GenericAccess || s.Uuid == GenericAttribute) continue;
            // one service at a time with its own time limit: Windows sometimes never answers the characteristics
            // of one service (seen on a companion); that service is skipped, the others still count
            var cs = await Characteristics(s, BluetoothCacheMode.Uncached, ct)
                ?? await Characteristics(s, BluetoothCacheMode.Cached, ct);
            if (cs == null)
            {
                Console.Error.WriteLine($"{DateTime.Now:HH:mm:ss} {Program.AddrText(addr)}: no characteristics of service {s.Uuid}");
                continue;
            }
            foreach (var c in cs) chars[Key(s.Uuid, c.Uuid)] = c;
        }
        if (chars.Count == 0) throw new Exception("the device gave no characteristics (remove its pairing in Windows and pair again)");
    }

    static async Task<IReadOnlyList<GattCharacteristic>?> Characteristics(GattDeviceService s, BluetoothCacheMode mode, CancellationToken ct)
    {
        using var one = CancellationTokenSource.CreateLinkedTokenSource(ct);
        one.CancelAfter(ServiceTimeoutMs);
        try
        {
            var cr = await s.GetCharacteristicsAsync(mode).AsTask(one.Token);
            return cr.Status == GattCommunicationStatus.Success ? cr.Characteristics : null;
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            return null;
        }
    }

    const int ServiceTimeoutMs = 4000;
    static readonly Guid GenericAccess = new("00001800-0000-1000-8000-00805f9b34fb");
    static readonly Guid GenericAttribute = new("00001801-0000-1000-8000-00805f9b34fb");

    static string Key(Guid s, Guid c) => s.ToString("D").ToLowerInvariant() + "/" + c.ToString("D").ToLowerInvariant();

    public GattCharacteristic? Find(string service, string ch) =>
        chars.TryGetValue(service.ToLowerInvariant() + "/" + ch.ToLowerInvariant(), out var c) ? c : null;

    public GattCharacteristic Char(string service, string ch) =>
        Find(service, ch) ?? throw new Exception("no characteristic " + ch);

    public async Task Subscribe(string service, string ch)
    {
        var c = Char(service, ch);
        var name = ch.ToLowerInvariant();
        c.ValueChanged += (_, a) => Program.Notified(addr, name, Program.Bytes(a.CharacteristicValue));
        var kind = c.CharacteristicProperties.HasFlag(GattCharacteristicProperties.Notify)
            ? GattClientCharacteristicConfigurationDescriptorValue.Notify
            : GattClientCharacteristicConfigurationDescriptorValue.Indicate;
        var res = await c.WriteClientCharacteristicConfigurationDescriptorWithResultAsync(kind);
        if (res.Status != GattCommunicationStatus.Success)
            throw new Exception("notifications not turned on: " + Program.Status(res.Status, res.ProtocolError));
    }

    /** Windows 11: a short connection interval for a transfer (many more packets a second). */
    public bool RequestFast()
    {
        if (!ApiInformation.IsTypePresent("Windows.Devices.Bluetooth.BluetoothLEPreferredConnectionParameters")) return false;
        try
        {
            var req = dev.RequestPreferredConnectionParameters(BluetoothLEPreferredConnectionParameters.ThroughputOptimized);
            fastRequest = req;
            return req.Status == BluetoothLEPreferredConnectionParametersRequestStatus.Success;
        }
        catch
        {
            return false;
        }
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        (fastRequest as IDisposable)?.Dispose();
        foreach (var s in services) s.Dispose();
        session.Dispose();
        dev.Dispose();
    }
}
