using System.IO;
using System.Text;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

using System;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Text.Json;

namespace MikuPulse;

// 仅使用 ATMOS II LCD 的厂商 HID 接口。另一个接口是鼠标，不能用来发送画面。
// 协议参考 https://github.com/KastanEr/atmos-lcd/blob/main/PROTOCOL.md
sealed class AtmosStorage : IDisposable
{
    [DllImport("hid.dll")]
    static extern void HidD_GetHidGuid(out Guid id);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    static extern int CM_Get_Device_Interface_List_SizeW(out int length, ref Guid id, string? device, int flags);

    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    static extern int CM_Get_Device_Interface_ListW(ref Guid id, string? device, [Out] char[] buffer, int length, int flags);

    [DllImport("hid.dll", SetLastError = true)]
    static extern bool HidD_SetOutputReport(SafeFileHandle handle, byte[] buffer, int size);

    [DllImport("hid.dll")]
    static extern bool HidD_GetFeature(SafeFileHandle handle, [In, Out] byte[] buffer, int size);

    public static string? Find()
    {
        HidD_GetHidGuid(out var id);
        if (CM_Get_Device_Interface_List_SizeW(out int count, ref id, null, 0) != 0) return null;
        var paths = new char[count];
        if (CM_Get_Device_Interface_ListW(ref id, null, paths, count, 0) != 0) return null;
        return new string(paths).Split('\0').FirstOrDefault(path =>
            path.Contains("vid_2516&pid_0222&mi_00", StringComparison.OrdinalIgnoreCase));
    }

    readonly FileStream usb;
    int session;

    public AtmosStorage()
    {
        string path = Find() ?? throw new IOException("未检测到 ATMOS II LCD");
        usb = new FileStream(path, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite, 1, true);
        byte[] caps = new byte[48];
        caps[0] = 0x14;
        if (!HidD_GetFeature(usb.SafeFileHandle, caps, caps.Length) ||
            BitConverter.ToUInt16(caps, 10) != 480 || BitConverter.ToUInt16(caps, 14) != 480 ||
            BitConverter.ToUInt16(caps, 36) != 1000 ||
            !HidD_SetOutputReport(usb.SafeFileHandle, new byte[] { 2, 4 }, 2))
        {
            usb.Dispose();
            throw new IOException("LCD 接口初始化失败，请确认型号并退出 MasterCTRL。");
        }
    }

    async Task<string> Exchange(string text)
    {
        byte[] packet = new byte[1024];
        int length = Encoding.ASCII.GetBytes(text, 0, text.Length, packet, 4) + 5;
        packet[0] = 0x1e;
        packet[1] = 0x5a;
        packet[2] = (byte)(length >> 8);
        packet[3] = (byte)length;
        for (int i = 2; i < length - 1; i++) packet[length - 1] += packet[i];
        packet[length] = 0x5a;

        using var timeout = new CancellationTokenSource(text.StartsWith("POST transport") ? 30000 : 3000);
        await usb.WriteAsync(packet, timeout.Token);
        int size = await usb.ReadAsync(packet, timeout.Token);
        if (size < 10 || packet[0] != 0x20 || packet[1] != 0x5a)
            throw new IOException("屏幕没有返回有效回执。");
        string reply = Encoding.ASCII.GetString(packet, 4, size - 4);
        if (!reply.StartsWith("1 200")) throw new IOException("屏幕未接受该指令。");
        // 移除固件在较长 JSON 中插入的控制字节。
        reply = new string(reply.Where(c => c >= 32).ToArray());
        int end = reply.LastIndexOf('}');
        return end >= 0 ? reply[..(end + 1)] : reply[..5];
    }

    Task<string> Send(string operation, string json)
    {
        long date = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        return Exchange($"{operation} 1\r\nSeqNumber=42\r\nDate={date}\r\n" +
                        $"ContentType=json\r\nContentLength={json.Length}\r\n\r\n{json}");
    }

    public async Task<(bool[] Slots, bool Sleep)> Query()
    {
        string reply = await Exchange("POST param 1\r\n");
        using var json = JsonDocument.Parse(reply[reply.IndexOf('{')..]);
        var root = json.RootElement;
        var slots = root.GetProperty("suspendMediaActive").EnumerateArray().Select(v => v.GetInt32() == 1).ToArray();
        return (slots, root.GetProperty("displayInSleep").GetInt32() == 1);
    }

    public Task<string> SetSleep(bool show) =>
        Send("POST displayInSleep", show ? "{\"enable\":true}" : "{\"enable\":false}");

    public async Task Clear(int slot)
    {
        foreach (string ext in new[] { "mp4", "jpg" })
        {
            string file = $"suspend_{slot}.{ext}";
            await Send("POST delMedia", JsonSerializer.Serialize(new { fileName = file, type = "suspend" }));
            await Task.Delay(60);
        }
        if ((await Query()).Slots[slot]) throw new IOException("设备未清除此位置。");
    }

    // 只向空位置上传。此通道不操作开机标志或固件。
    public async Task Store(int slot, byte[] data, bool video)
    {
        if ((await Query()).Slots[slot]) throw new IOException("此位置已有内容，请选择空位置。");
        string fileName = $"suspend_{slot}." + (video ? "mp4" : "jpg");
        string begin = JsonSerializer.Serialize(new { fileName, fileSize = data.Length, type = "suspend" });
        if (!(await Send("POST transport", begin)).Contains("\"success\""))
            throw new IOException("设备未接受文件。");
        await Task.Delay(300);
        await Task.Run(() => WriteData(data));
        await Task.Delay(500);
        string finish = JsonSerializer.Serialize(new { fileName, md5 = 1111111 });
        if (!(await Send("POST transported", finish)).Contains("\"success\"") ||
            !(await Query()).Slots[slot])
            throw new IOException("设备没有确认保存，请重新读取位置。");
    }

    async Task WriteData(byte[] data)
    {
        int count = (data.Length + 999) / 1000;
        session = (session + 1) % 60;
        using var timeout = new CancellationTokenSource(90000);
        for (int i = 0; i < count; i++)
        {
            int n = Math.Min(1000, data.Length - i * 1000);
            byte[] packet = new byte[1024];
            packet[0] = 0x1f;
            packet[1] = 0x5c;
            packet[2] = (byte)((n + 20) >> 8);
            packet[3] = (byte)(n + 20);
            packet[4] = (byte)session;
            packet[5] = (byte)(count >> 8);
            packet[6] = (byte)count;
            packet[7] = (byte)(i >> 8);
            packet[8] = (byte)i;
            packet[9] = 0;
            Array.Copy(data, i * 1000, packet, 24, n);
            await usb.WriteAsync(packet, timeout.Token);
        }
        byte[] ack = new byte[1024];
        timeout.CancelAfter(5000);
        int size = await usb.ReadAsync(ack, timeout.Token);
        if (size < 10 || ack[0] != 0x20 || !Encoding.ASCII.GetString(ack).Contains("AckNumber=0"))
            throw new IOException("文件传输未收到确认。");
    }

    public Task<string> Restore() => Send("POST realtimeDisplay", "{\"enable\":false}");
    public void Dispose() => usb.Dispose();
}
