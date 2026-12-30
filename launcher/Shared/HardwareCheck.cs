using System.Runtime.InteropServices;
using System.Text;

namespace CrimsonShift.Launcher.Setup;

public sealed record GpuInfo(string Name, bool Discrete, ulong DeviceLocalBytes, uint ApiVersion, uint VendorId = 0)
{
    public string VulkanVersion => $"{ApiVersion >> 22}.{(ApiVersion >> 12) & 0x3FF}";
    public bool SupportsVulkan13 =>
        (ApiVersion >> 22) > 1 || ((ApiVersion >> 22) == 1 && ((ApiVersion >> 12) & 0x3FF) >= 3);
}

public sealed record HardwareInfo(
    GpuInfo? Gpu,
    int LogicalProcessors,
    int PhysicalCores,
    bool Direct3D11,
    string? LosslessScalingDllPath)
{
    public bool UsesDirect3D11 => Direct3D11 && Gpu is not { SupportsVulkan13: true };
    public bool HasLosslessScaling => !string.IsNullOrEmpty(LosslessScalingDllPath);
}

public sealed record HardwareRecommendation(
    string QualityPreset,
    string BypassStage,
    string Msaa,
    string Upscaler,
    string Label,
    string Reason,
    string? Warning);

/// <summary>Hardware capability probe (Vulkan 1.3 GPU, CPU topology, D3D11 fallback,
/// and Steam Lossless Scaling runtime check matching ShiftGlue's vulkan_lsfg_frame_generator.cpp).</summary>
public static class HardwareCheck
{
    public const ulong CapableDeviceLocalBytes = 6UL << 30;
    public const int CapableLogicalProcessors = 6;
    public const int SteadySixtyCores = 4;
    public const int UltraLowCores = 2;

    // Canonical Slice R5 Retail Pure zero-CLI defaults (synced with C++ REXCVAR defaults).
    public static IReadOnlyDictionary<string, string> DefaultRetailPureSettings() =>
        new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["crimson_native_renderer"] = "\"native\"",
            ["crimson_native_renderer_quality"] = "4",
            ["crimson_native_renderer_bypass_stage"] = "5",
            ["crimson_native_renderer_msaa"] = "2",
            ["crimson_shift_skip_copyright_screen"] = "true",
            ["crimson_shift_skip_intro_fmv"] = "true",
            ["crimson_shift_allow_fmv_skip"] = "true",
        };

    public static HardwareInfo Probe(string? configuredLsfgDll = null)
    {
        GpuInfo? gpu = null;
        if (OperatingSystem.IsWindows())
        {
            try { gpu = ProbeVulkanWindows(); }
            catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or SEHException) { }
        }
        var d3d11 = false;
        if (OperatingSystem.IsWindows() && gpu is not { SupportsVulkan13: true })
        {
            try { d3d11 = ProbeDirect3D11Windows(); }
            catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or SEHException) { }
        }
        var cores = OperatingSystem.IsWindows() ? PhysicalCoreCountWindows() : Math.Max(1, Environment.ProcessorCount / 2);
        var lsfgDll = FindSteamLosslessScalingDll(configuredLsfgDll);
        return new HardwareInfo(gpu, Environment.ProcessorCount, cores, d3d11, lsfgDll);
    }

    public static HardwareRecommendation Recommend(HardwareInfo info)
    {
        string? warning = info.UsesDirect3D11
            ? "No Vulkan 1.3 driver was detected; update your GPU driver to enable Native ForzaTech Vulkan 1.3."
            : info.Gpu switch
            {
                null when OperatingSystem.IsWindows() =>
                    "No Vulkan GPU was detected. Install the latest AMD, Intel, or NVIDIA graphics driver.",
                { SupportsVulkan13: false } gpu =>
                    $"Crimson Shift needs Vulkan 1.3; this driver reports Vulkan {gpu.VulkanVersion}. Update your graphics driver.",
                _ => null
            };

        if (info.Gpu is { Discrete: true } discrete && discrete.DeviceLocalBytes >= CapableDeviceLocalBytes &&
            info.LogicalProcessors >= CapableLogicalProcessors)
        {
            var ultra = discrete.DeviceLocalBytes >= (10UL << 30);
            var upscaler = discrete.VendorId == 0x10DE ? "dlss" : "bilinear";
            return new HardwareRecommendation(
                QualityPreset: "4",
                BypassStage: "5",
                Msaa: "2",
                Upscaler: upscaler,
                Label: ultra ? "Retail Pure · Stage 5 (4K Ready)" : "Retail Pure · Stage 5",
                Reason: "Discrete Vulkan 1.3 GPU with 6 GB+ VRAM detected.",
                Warning: warning);
        }

        if (info.Gpu is { Discrete: false } && info.PhysicalCores > 0 && info.PhysicalCores <= UltraLowCores)
        {
            return new HardwareRecommendation(
                QualityPreset: "0",
                BypassStage: "5",
                Msaa: "1",
                Upscaler: "fsr3",
                Label: "Low · FSR 3",
                Reason: $"Integrated graphics with {info.PhysicalCores} CPU cores.",
                Warning: warning);
        }

        if (info.PhysicalCores > 0 && info.PhysicalCores < SteadySixtyCores)
        {
            return new HardwareRecommendation(
                QualityPreset: "1",
                BypassStage: "5",
                Msaa: "2",
                Upscaler: "fsr3",
                Label: "Medium · Stage 5",
                Reason: $"{info.PhysicalCores} CPU cores: balanced native quality.",
                Warning: warning);
        }

        return new HardwareRecommendation(
            QualityPreset: "4",
            BypassStage: "5",
            Msaa: "2",
            Upscaler: "bilinear",
            Label: "Retail Pure · Stage 5",
            Reason: "Faithful Forza Motorsport 4 TU4 look with Native ForzaTech Vulkan 1.3.",
            Warning: warning);
    }

    public static string Describe(HardwareInfo info)
    {
        var sb = new StringBuilder();
        if (info.Gpu is { } gpu)
        {
            sb.Append($"{gpu.Name} · {FormatBytes(gpu.DeviceLocalBytes)} {(gpu.Discrete ? "VRAM" : "shared")}" +
                      $" · Vulkan {gpu.VulkanVersion}");
        }
        else
        {
            sb.Append(OperatingSystem.IsWindows() ? "Vulkan 1.3 GPU not probed" : "Vulkan 1.3 desktop runtime");
        }
        sb.Append(info.PhysicalCores > 0
            ? $" · {info.PhysicalCores} cores / {info.LogicalProcessors} threads"
            : $" · {info.LogicalProcessors} threads");
        sb.Append(info.HasLosslessScaling ? " · Steam Lossless Scaling detected" : "");
        return sb.ToString();
    }

    public static string DriverPage(GpuInfo? gpu) => gpu?.VendorId switch
    {
        0x1002 => "https://www.amd.com/en/support/download/drivers.html",
        0x10DE => "https://www.nvidia.com/en-us/drivers/",
        0x8086 => "https://www.intel.com/content/www/us/en/download-center/home.html",
        _ => "https://vulkan.lunarg.com/"
    };

    /// <summary>Checks whether Steam Lossless Scaling (Lossless.dll) is installed locally,
    /// using the exact same libraryfolders.vdf + steamapps/common/Lossless Scaling/Lossless.dll
    /// search rule as ShiftGlue's VulkanLsfgFrameGenerator.</summary>
    public static string? FindSteamLosslessScalingDll(
        string? configuredLsfgDll = null,
        IEnumerable<string>? steamRootOverrides = null)
    {
        if (!string.IsNullOrWhiteSpace(configuredLsfgDll))
            return File.Exists(configuredLsfgDll) ? Path.GetFullPath(configuredLsfgDll) : null;

        foreach (var library in GetSteamLibraries(steamRootOverrides))
        {
            var dll = Path.Combine(library, "steamapps", "common", "Lossless Scaling", "Lossless.dll");
            if (File.Exists(dll)) return dll;
        }
        return null;
    }

    public static IReadOnlyList<string> GetSteamLibraries(IEnumerable<string>? steamRootOverrides = null)
    {
        var roots = new List<string>();
        if (steamRootOverrides is not null)
        {
            roots.AddRange(steamRootOverrides);
        }
        else if (OperatingSystem.IsWindows())
        {
            foreach (var envVar in new[] { "ProgramFiles(x86)", "ProgramFiles" })
            {
                var baseDir = Environment.GetEnvironmentVariable(envVar);
                if (!string.IsNullOrWhiteSpace(baseDir))
                    roots.Add(Path.Combine(baseDir, "Steam"));
            }
            foreach (var drive in new[] { "C:", "D:", "E:" })
                roots.Add(Path.Combine(drive + Path.DirectorySeparatorChar, "Steam"));
        }
        else
        {
            var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            if (!string.IsNullOrWhiteSpace(home))
            {
                roots.Add(Path.Combine(home, ".local", "share", "Steam"));
                roots.Add(Path.Combine(home, ".steam", "steam"));
                roots.Add(Path.Combine(home, ".var", "app", "com.valvesoftware.Steam", ".local", "share", "Steam"));
            }
        }

        var libraries = new List<string>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        void AddLibrary(string candidate)
        {
            if (string.IsNullOrWhiteSpace(candidate)) return;
            try
            {
                var full = Path.GetFullPath(candidate);
                if (!Directory.Exists(Path.Combine(full, "steamapps"))) return;
                if (seen.Add(full)) libraries.Add(full);
            }
            catch (Exception ex) when (ex is IOException or ArgumentException or NotSupportedException) { }
        }

        foreach (var root in roots)
        {
            AddLibrary(root);
            var vdfPath = Path.Combine(root, "steamapps", "libraryfolders.vdf");
            if (!File.Exists(vdfPath)) continue;
            try
            {
                foreach (var parsed in ParseSteamLibraryFoldersVdf(File.ReadAllText(vdfPath)))
                    AddLibrary(parsed);
            }
            catch (IOException) { }
        }
        return libraries;
    }

    public static IReadOnlyList<string> ParseSteamLibraryFoldersVdf(string vdfContent)
    {
        var results = new List<string>();
        foreach (var line in vdfContent.Split('\n'))
        {
            var key = line.IndexOf("\"path\"", StringComparison.OrdinalIgnoreCase);
            if (key < 0) continue;
            var open = line.IndexOf('"', key + 6);
            if (open < 0) continue;
            var close = line.IndexOf('"', open + 1);
            if (close < 0) continue;
            var sb = new StringBuilder(close - open);
            for (var i = open + 1; i < close; i++)
            {
                if (line[i] == '\\' && i + 1 < close) i++;
                sb.Append(line[i]);
            }
            if (sb.Length > 0) results.Add(sb.ToString());
        }
        return results;
    }

    private static string FormatBytes(ulong bytes) =>
        bytes >= 1UL << 30 ? $"{bytes / (double)(1UL << 30):0.#} GB" : $"{bytes >> 20} MB";

    // ---- Windows native probes ----

    [DllImport("d3d11.dll")]
    private static extern int D3D11CreateDevice(IntPtr adapter, int driverType, IntPtr software, uint flags,
        int[] featureLevels, uint featureLevelCount, uint sdkVersion, IntPtr device, IntPtr featureLevel,
        IntPtr context);

    private static bool ProbeDirect3D11Windows() =>
        D3D11CreateDevice(IntPtr.Zero, 1, IntPtr.Zero, 0, [0xB000], 1, 7, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero) >= 0;

    private const int VkStructureTypeApplicationInfo = 0;
    private const int VkStructureTypeInstanceCreateInfo = 1;
    private const int VkPhysicalDeviceTypeDiscrete = 2;
    private const uint VkMemoryHeapDeviceLocal = 1;

    [StructLayout(LayoutKind.Sequential)]
    private struct VkApplicationInfo
    {
        public int sType;
        public IntPtr pNext;
        public IntPtr pApplicationName;
        public uint applicationVersion;
        public IntPtr pEngineName;
        public uint engineVersion;
        public uint apiVersion;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct VkInstanceCreateInfo
    {
        public int sType;
        public IntPtr pNext;
        public uint flags;
        public IntPtr pApplicationInfo;
        public uint enabledLayerCount;
        public IntPtr ppEnabledLayerNames;
        public uint enabledExtensionCount;
        public IntPtr ppEnabledExtensionNames;
    }

    [DllImport("vulkan-1.dll")]
    private static extern int vkCreateInstance(ref VkInstanceCreateInfo createInfo, IntPtr allocator, out IntPtr instance);
    [DllImport("vulkan-1.dll")]
    private static extern void vkDestroyInstance(IntPtr instance, IntPtr allocator);
    [DllImport("vulkan-1.dll")]
    private static extern int vkEnumeratePhysicalDevices(IntPtr instance, ref uint count, IntPtr[]? devices);
    [DllImport("vulkan-1.dll")]
    private static extern void vkGetPhysicalDeviceProperties(IntPtr device, byte[] properties);
    [DllImport("vulkan-1.dll")]
    private static extern void vkGetPhysicalDeviceMemoryProperties(IntPtr device, byte[] properties);

    private static GpuInfo? ProbeVulkanWindows()
    {
        var name = Marshal.StringToHGlobalAnsi("Crimson Shift Launcher");
        var app = Marshal.AllocHGlobal(Marshal.SizeOf<VkApplicationInfo>());
        try
        {
            Marshal.StructureToPtr(new VkApplicationInfo
            {
                sType = VkStructureTypeApplicationInfo,
                pApplicationName = name,
                apiVersion = (1u << 22) | (1u << 12)
            }, app, false);
            var create = new VkInstanceCreateInfo { sType = VkStructureTypeInstanceCreateInfo, pApplicationInfo = app };
            if (vkCreateInstance(ref create, IntPtr.Zero, out var instance) != 0) return null;
            try
            {
                uint count = 0;
                if (vkEnumeratePhysicalDevices(instance, ref count, null) != 0 || count == 0) return null;
                var devices = new IntPtr[count];
                if (vkEnumeratePhysicalDevices(instance, ref count, devices) < 0) return null;
                GpuInfo? best = null;
                foreach (var device in devices.Take((int)count))
                {
                    var gpu = DescribeDevice(device);
                    if (best is null || (gpu.Discrete && !best.Discrete) ||
                        (gpu.Discrete == best.Discrete && gpu.DeviceLocalBytes > best.DeviceLocalBytes))
                        best = gpu;
                }
                return best;
            }
            finally { vkDestroyInstance(instance, IntPtr.Zero); }
        }
        finally
        {
            Marshal.FreeHGlobal(app);
            Marshal.FreeHGlobal(name);
        }
    }

    private static GpuInfo DescribeDevice(IntPtr device)
    {
        var properties = new byte[1024];
        vkGetPhysicalDeviceProperties(device, properties);
        var apiVersion = BitConverter.ToUInt32(properties, 0);
        var vendorId = BitConverter.ToUInt32(properties, 8);
        var deviceType = BitConverter.ToInt32(properties, 16);
        var nameBytes = properties.AsSpan(20, 256);
        var len = nameBytes.IndexOf((byte)0);
        var deviceName = Encoding.UTF8.GetString(len < 0 ? nameBytes : nameBytes[..len]);

        var memory = new byte[1024];
        vkGetPhysicalDeviceMemoryProperties(device, memory);
        var heapCount = Math.Min(BitConverter.ToUInt32(memory, 260), 16u);
        ulong deviceLocal = 0;
        for (var h = 0; h < heapCount; h++)
        {
            var size = BitConverter.ToUInt64(memory, 264 + h * 16);
            var flags = BitConverter.ToUInt32(memory, 272 + h * 16);
            if ((flags & VkMemoryHeapDeviceLocal) != 0) deviceLocal = Math.Max(deviceLocal, size);
        }
        return new GpuInfo(deviceName, deviceType == VkPhysicalDeviceTypeDiscrete, deviceLocal, apiVersion, vendorId);
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetLogicalProcessorInformationEx(int relationship, IntPtr buffer, ref uint length);

    private static int PhysicalCoreCountWindows()
    {
        uint length = 0;
        GetLogicalProcessorInformationEx(0, IntPtr.Zero, ref length);
        if (length == 0) return 0;
        var buffer = Marshal.AllocHGlobal((int)length);
        try
        {
            if (!GetLogicalProcessorInformationEx(0, buffer, ref length)) return 0;
            var cores = 0;
            for (uint offset = 0; offset < length;)
            {
                var size = (uint)Marshal.ReadInt32(buffer, (int)offset + 4);
                if (size == 0) break;
                cores++;
                offset += size;
            }
            return cores;
        }
        finally { Marshal.FreeHGlobal(buffer); }
    }
}
