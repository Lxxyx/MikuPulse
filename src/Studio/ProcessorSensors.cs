using System;
using System.IO.MemoryMappedFiles;
using System.Linq;
using System.Threading;
using LibreHardwareMonitor.Hardware;

namespace MikuPulse;

// 只有读取处理器封装数据需要管理员权限。USB、网络、设置窗口仍使用普通权限。
internal static class ProcessorSensors
{
    internal static void Run(int id)
    {
        string name = $@"Local\MikuPulse.Cpu.{id}";
        var computer = new Computer { IsCpuEnabled = true };
        try
        {
            computer.Open();
            var cpu = computer.Hardware.FirstOrDefault(h => h.HardwareType == HardwareType.Cpu);
            if (cpu == null) return;

            int Read(SensorType type, string label)
            {
                float? value = cpu.Sensors.FirstOrDefault(s => s.SensorType == type && s.Name == label)?.Value;
                return value is > 0 && float.IsFinite(value.Value) ? (int)Math.Round(value.Value) : -1;
            }

            while (true)
            {
                // 每轮释放映射。用户换走这些指标或退出托盘时，映射消失，采集随之结束。
                using (var map = MemoryMappedFile.OpenExisting(name, MemoryMappedFileRights.ReadWrite))
                using (var view = map.CreateViewAccessor())
                {
                    cpu.Update();
                    view.Write(0, Read(SensorType.Temperature, "CPU Package"));
                    view.Write(4, Read(SensorType.Power, "CPU Package"));
                    view.Write(8, Read(SensorType.Temperature, "Core Max"));
                    view.Write(12, (uint)Environment.TickCount);
                }
                Thread.Sleep(1000);
            }
        }
        catch (Exception)
        {
            // 映射已关闭或传感器不可用，后台将显示缺省值。
        }
        finally
        {
            computer.Close();
        }
    }
}
