// Host-only fixed-layout GPT/FAT32 writer and independent on-image reader.
// PowerShell Add-Type compiles this using the Windows .NET runtime, not kernel tools.
using System;
using System.IO;
using System.Text;
using System.Collections.Generic;

public static class SeyrixUsbImage
{
    public const int Sector = 512, Sectors = 262144, EspStart = 2048;
    public const int EspEnd = Sectors - 34, Reserved = 32, FatSectors = 2048;
    const int EspSectors = EspEnd - EspStart + 1;
    const int DataStart = EspStart + Reserved + 2 * FatSectors;
    const int Clusters = EspSectors - Reserved - 2 * FatSectors;
    static readonly Guid EspType = new Guid("c12a7328-f81f-11d2-ba4b-00a0c93ec93b");
    static readonly Guid DiskId = new Guid("975bbf84-08d6-466b-99f6-178a9eba8314");
    static readonly Guid PartitionId = new Guid("a9cbf9a2-8e26-4bd7-a1ca-83b87c33db54");
    static void Require(bool condition, string message) { if (!condition) throw new InvalidDataException(message); }
    static void Put(byte[] b, int o, byte[] v) { Buffer.BlockCopy(v, 0, b, o, v.Length); }
    static void U16(byte[] b, int o, ushort v) { Put(b, o, BitConverter.GetBytes(v)); }
    static void U32(byte[] b, int o, uint v) { Put(b, o, BitConverter.GetBytes(v)); }
    static void U64(byte[] b, int o, ulong v) { Put(b, o, BitConverter.GetBytes(v)); }
    static ushort R16(byte[] b, int o) { return BitConverter.ToUInt16(b, o); }
    static uint R32(byte[] b, int o) { return BitConverter.ToUInt32(b, o); }
    static ulong R64(byte[] b, int o) { return BitConverter.ToUInt64(b, o); }
    static void Ascii(byte[] b, int o, string s) { Put(b, o, Encoding.ASCII.GetBytes(s)); }
    static uint Crc(byte[] b, int o, int n)
    {
        uint c = 0xffffffff;
        for (int i = o; i < o + n; ++i) {
            c ^= b[i];
            for (int j = 0; j < 8; ++j) c = (c >> 1) ^ ((c & 1) != 0 ? 0xedb88320u : 0u);
        }
        return ~c;
    }
    static bool Equal(byte[] a, int ao, byte[] b, int bo, int n)
    {
        for (int i = 0; i < n; ++i) if (a[ao + i] != b[bo + i]) return false;
        return true;
    }
    static int ClusterOffset(int c) { return (DataStart + c - 2) * Sector; }
    static void Fat(byte[] image, int cluster, uint value)
    {
        for (int i = 0; i < 2; ++i) U32(image, (EspStart + Reserved + i * FatSectors) * Sector + cluster * 4, value);
    }
    static void Header(byte[] image, int lba, int other, int entries)
    {
        int o = lba * Sector;
        Ascii(image, o, "EFI PART"); U32(image, o + 8, 0x10000); U32(image, o + 12, 92);
        U64(image, o + 24, (ulong)lba); U64(image, o + 32, (ulong)other);
        U64(image, o + 40, 34); U64(image, o + 48, Sectors - 34);
        Put(image, o + 56, DiskId.ToByteArray()); U64(image, o + 72, (ulong)entries);
        U32(image, o + 80, 128); U32(image, o + 84, 128);
        U32(image, o + 88, Crc(image, entries * Sector, 128 * 128));
        U32(image, o + 16, Crc(image, o, 92));
    }
    static byte Checksum(byte[] shortName)
    {
        byte sum = 0;
        foreach (byte c in shortName) sum = (byte)(((sum & 1) << 7) + (sum >> 1) + c);
        return sum;
    }
    static void Entry(byte[] image, int directory, ref int slot, string name,
                      string shortName, byte attributes, int cluster, int length)
    {
        byte[] shortBytes = Encoding.ASCII.GetBytes(shortName);
        Require(shortBytes.Length == 11, "Invalid short name");
        int[] positions = {1,3,5,7,9,14,16,18,20,22,24,28,30};
        if (name != null) {
            int count = (name.Length + 12) / 13;
            for (int part = count; part > 0; --part) {
                int lfn = ClusterOffset(directory) + slot++ * 32;
                image[lfn] = (byte)(part | (part == count ? 0x40 : 0));
                image[lfn + 11] = 0x0f; image[lfn + 13] = Checksum(shortBytes);
                for (int j = 0; j < 13; ++j) {
                    int index = (part - 1) * 13 + j;
                    U16(image, lfn + positions[j], index < name.Length ? (ushort)name[index] :
                        (index == name.Length ? (ushort)0 : (ushort)0xffff));
                }
            }
        }
        Require(slot < 16, "Boot directory exceeded one cluster");
        int o = ClusterOffset(directory) + slot++ * 32;
        Put(image, o, shortBytes); image[o + 11] = attributes;
        U16(image, o + 14, 0); U16(image, o + 16, 0x5c21); U16(image, o + 18, 0x5c21);
        U16(image, o + 20, (ushort)(cluster >> 16)); U16(image, o + 24, 0x5c21);
        U16(image, o + 26, (ushort)cluster); U32(image, o + 28, (uint)length);
    }
    static int FileData(byte[] image, byte[] data, ref int next)
    {
        Require(data.Length > 0, "Empty boot file");
        int count = (data.Length + Sector - 1) / Sector, start = next;
        Require(count <= Clusters + 2 - next, "Boot files exceed ESP capacity");
        Put(image, ClusterOffset(start), data);
        for (int i = 0; i < count; ++i) {
            Fat(image, next, i + 1 == count ? 0x0fffffffu : (uint)(next + 1));
            ++next;
        }
        return start;
    }
    public static byte[] Create(byte[] efi, byte[] kernel, byte[] config)
    {
        return CreateCore(efi, kernel, config, null, false);
    }
    public static byte[] Create(byte[] efi, byte[] kernel, byte[] config, byte[] initramfs)
    {
        return CreateCore(efi, kernel, config, initramfs, false);
    }
    public static byte[] CreateInventoryOnlyPreflight(byte[] efi, byte[] kernel, byte[] config, byte[] initramfs)
    {
        Require(IsInertInitramfs(initramfs), "Inventory-only preflight initramfs must be the inert 64-byte placeholder");
        return CreateCore(efi, kernel, config, initramfs, true);
    }
    private static byte[] CreateCore(byte[] efi, byte[] kernel, byte[] config, byte[] initramfs,
                                     bool allowInertInitramfs)
    {
        byte[] image = new byte[Sectors * Sector];
        // Protective MBR only: no BIOS loader or hybrid entries.
        image[447] = 0; image[448] = 2; image[450] = 0xee;
        image[451] = 0xff; image[452] = 0xff; image[453] = 0xff;
        U32(image, 454, 1); U32(image, 458, Sectors - 1); U16(image, 510, 0xaa55);
        int p = 2 * Sector;
        Put(image, p, EspType.ToByteArray()); Put(image, p + 16, PartitionId.ToByteArray());
        U64(image, p + 32, EspStart); U64(image, p + 40, EspEnd);
        Put(image, p + 56, Encoding.Unicode.GetBytes("Seyrix EFI System"));
        Buffer.BlockCopy(image, p, image, (Sectors - 33) * Sector, 128 * 128);
        Header(image, 1, Sectors - 1, 2); Header(image, Sectors - 1, 1, Sectors - 33);
        int v = EspStart * Sector;
        image[v] = 0xeb; image[v + 1] = 0x58; image[v + 2] = 0x90; Ascii(image, v + 3, "SEYRIX  ");
        U16(image, v + 11, Sector); image[v + 13] = 1; U16(image, v + 14, Reserved);
        image[v + 16] = 2; image[v + 21] = 0xf8; U16(image, v + 24, 63); U16(image, v + 26, 255);
        U32(image, v + 28, EspStart); U32(image, v + 32, EspSectors); U32(image, v + 36, FatSectors);
        U32(image, v + 44, 2); U16(image, v + 48, 1); U16(image, v + 50, 6);
        image[v + 64] = 0x80; image[v + 66] = 0x29; U32(image, v + 67, 0x53595258);
        Ascii(image, v + 71, "SEYRIX USB "); Ascii(image, v + 82, "FAT32   "); U16(image, v + 510, 0xaa55);
        U16(image, v + 2 * Sector + 510, 0xaa55);
        Fat(image, 0, 0x0ffffff8); Fat(image, 1, 0x0fffffff);
        for (int i = 2; i <= 5; ++i) Fat(image, i, 0x0fffffff);
        int next = 6;
        int efiCluster = FileData(image, efi, ref next);
        int kernelCluster = FileData(image, kernel, ref next);
        int configCluster = FileData(image, config, ref next);
        int initramfsCluster = initramfs == null ? 0 : FileData(image, initramfs, ref next);
        int slot = 0;
        Entry(image, 2, ref slot, null, "SEYRIX USB ", 8, 0, 0);
        Entry(image, 2, ref slot, null, "EFI        ", 16, 3, 0);
        Entry(image, 2, ref slot, null, "BOOT       ", 16, 5, 0);
        Entry(image, 2, ref slot, "limine.conf", "LIMINE~1CON", 32, configCluster, config.Length);
        slot = 0;
        Entry(image, 3, ref slot, null, ".          ", 16, 3, 0);
        Entry(image, 3, ref slot, null, "..         ", 16, 0, 0);
        Entry(image, 3, ref slot, null, "BOOT       ", 16, 4, 0);
        slot = 0;
        Entry(image, 4, ref slot, null, ".          ", 16, 4, 0);
        Entry(image, 4, ref slot, null, "..         ", 16, 3, 0);
        Entry(image, 4, ref slot, "BOOTX64.EFI", "BOOTX64 EFI", 32, efiCluster, efi.Length);
        slot = 0;
        Entry(image, 5, ref slot, null, ".          ", 16, 5, 0);
        Entry(image, 5, ref slot, null, "..         ", 16, 0, 0);
        Entry(image, 5, ref slot, "seyrix-kernel.elf", "SEYRIX~1ELF", 32, kernelCluster, kernel.Length);
        if (initramfs != null) Entry(image, 5, ref slot, "initramfs.sxr", "INITRA~1SXR", 32, initramfsCluster, initramfs.Length);
        int info = v + Sector;
        U32(image, info, 0x41615252); U32(image, info + 484, 0x61417272);
        U32(image, info + 488, (uint)(Clusters - (next - 2))); U32(image, info + 492, (uint)next);
        U32(image, info + 508, 0xaa550000);
        Buffer.BlockCopy(image, v, image, v + 6 * Sector, 3 * Sector);
        ValidateCore(image, efi, kernel, config, initramfs, allowInertInitramfs);
        return image;
    }
    private static bool IsInertInitramfs(byte[] initramfs)
    {
        if (initramfs == null || initramfs.Length != 64) return false;
        foreach (byte value in initramfs) if (value != 0) return false;
        return true;
    }

    static void ValidateHeader(byte[] image, int lba, int other, int entries)
    {
        int o = lba * Sector;
        Require(Encoding.ASCII.GetString(image, o, 8) == "EFI PART" && R32(image, o + 8) == 0x10000 &&
            R32(image, o + 12) == 92 && R32(image, o + 20) == 0, "GPT header signature/revision/size");
        byte[] header = new byte[92]; Buffer.BlockCopy(image, o, header, 0, 92);
        uint checksum = R32(header, 16); U32(header, 16, 0);
        Require(Crc(header, 0, 92) == checksum, "GPT header CRC");
        Require(R64(image, o + 24) == (ulong)lba && R64(image, o + 32) == (ulong)other &&
            R64(image, o + 40) == 34 && R64(image, o + 48) == Sectors - 34 &&
            Equal(image, o + 56, DiskId.ToByteArray(), 0, 16) && R64(image, o + 72) == (ulong)entries &&
            R32(image, o + 80) == 128 && R32(image, o + 84) == 128, "GPT geometry");
        Require(R32(image, o + 88) == Crc(image, entries * Sector, 128 * 128), "GPT partition array CRC");
    }
    sealed class Reader
    {
        readonly byte[] image;
        readonly HashSet<int> owned = new HashSet<int>();
        public Reader(byte[] bytes) { image = bytes; }
        int Next(int c)
        {
            Require(c >= 2 && c < Clusters + 2, "FAT cluster outside volume");
            return (int)(R32(image, (EspStart + Reserved) * Sector + c * 4) & 0x0fffffff);
        }
        byte[] Chain(int first)
        {
            using (MemoryStream output = new MemoryStream()) {
                int c = first;
                while (true) {
                    Require(c >= 2 && c < Clusters + 2 && owned.Add(c), "Invalid/cyclic/cross-linked FAT chain");
                    output.Write(image, ClusterOffset(c), Sector);
                    int n = Next(c);
                    if (n >= 0x0ffffff8) break;
                    c = n;
                }
                return output.ToArray();
            }
        }
        public Dictionary<string, byte[]> Files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        public void Directory(int first, string path, int depth)
        {
            Require(depth <= 3, "Directory depth exceeded");
            byte[] bytes = Chain(first);
            string longName = ""; int order = 0; byte checksum = 0;
            int[] positions = {1,3,5,7,9,14,16,18,20,22,24,28,30};
            for (int o = 0; o < bytes.Length; o += 32) {
                if (bytes[o] == 0) { Require(order == 0, "Unterminated long filename"); return; }
                Require(bytes[o] != 0xe5, "Unexpected deleted directory entry");
                byte attr = bytes[o + 11];
                if (attr == 15) {
                    int sequence = bytes[o] & 0x1f;
                    if ((bytes[o] & 0x40) != 0) { Require(order == 0, "Broken LFN sequence"); order = sequence; checksum = bytes[o + 13]; longName = ""; }
                    Require(sequence > 0 && sequence == order && checksum == bytes[o + 13] &&
                        bytes[o + 12] == 0 && R16(bytes, o + 26) == 0, "Invalid LFN metadata");
                    StringBuilder part = new StringBuilder();
                    foreach (int offset in positions) { ushort ch = R16(bytes, o + offset); if (ch != 0 && ch != 0xffff) part.Append((char)ch); }
                    longName = part.ToString() + longName; --order;
                    continue;
                }
                byte[] shortBytes = new byte[11]; Buffer.BlockCopy(bytes, o, shortBytes, 0, 11);
                Require(order == 0 && (longName.Length == 0 || Checksum(shortBytes) == checksum), "LFN checksum/order");
                string name = longName;
                if (name.Length == 0) {
                    name = Encoding.ASCII.GetString(shortBytes, 0, 8).TrimEnd();
                    string ext = Encoding.ASCII.GetString(shortBytes, 8, 3).TrimEnd();
                    if (ext.Length != 0) name += "." + ext;
                }
                longName = "";
                if ((attr & 8) != 0 || name == "." || name == "..") continue;
                int c = (R16(bytes, o + 20) << 16) | R16(bytes, o + 26);
                if ((attr & 16) != 0) { Directory(c, path + name + "/", depth + 1); continue; }
                uint size = R32(bytes, o + 28); byte[] contents = Chain(c);
                Require(size > 0 && size <= contents.Length && contents.Length - size < Sector, "File length/chain mismatch");
                byte[] file = new byte[(int)size]; Buffer.BlockCopy(contents, 0, file, 0, file.Length);
                Files.Add(path + name, file);
            }
            Require(order == 0, "Unterminated LFN chain");
        }
        public void Allocation()
        {
            int free = 0;
            for (int c = 2; c < Clusters + 2; ++c) {
                if (Next(c) == 0) { ++free; Require(!owned.Contains(c), "Referenced free cluster"); }
                else Require(owned.Contains(c), "Orphan FAT allocation");
            }
            Require(R32(image, (EspStart + 1) * Sector + 488) == (uint)free, "FSInfo free count");
            int next = (int)R32(image, (EspStart + 1) * Sector + 492);
            Require(next >= 2 && next < Clusters + 2 && Next(next) == 0, "FSInfo next-free hint");
        }
    }
    public static void Validate(byte[] image, byte[] efi, byte[] kernel, byte[] config)
    {
        Validate(image, efi, kernel, config, null);
    }
    public static void Validate(byte[] image, byte[] efi, byte[] kernel, byte[] config, byte[] initramfs)
    {
        ValidateCore(image, efi, kernel, config, initramfs, false);
    }
    public static void ValidateInventoryOnlyPreflight(byte[] image, byte[] efi, byte[] kernel, byte[] config,
                                                       byte[] initramfs)
    {
        Require(IsInertInitramfs(initramfs), "Inventory-only preflight initramfs must be the inert 64-byte placeholder");
        ValidateCore(image, efi, kernel, config, initramfs, true);
    }
    private static void ValidateCore(byte[] image, byte[] efi, byte[] kernel, byte[] config, byte[] initramfs,
                                     bool allowInertInitramfs)
    {
        Require(image.Length == Sectors * Sector, "Raw image must be exactly 128 MiB");
        Require(R16(image, 510) == 0xaa55 && image[446] == 0 && image[450] == 0xee &&
            R32(image, 454) == 1 && R32(image, 458) == Sectors - 1, "Protective MBR");
        for (int i = 462; i < 510; ++i) Require(image[i] == 0, "Unexpected hybrid MBR entry");
        ValidateHeader(image, 1, Sectors - 1, 2); ValidateHeader(image, Sectors - 1, 1, Sectors - 33);
        Require(Equal(image, 2 * Sector, image, (Sectors - 33) * Sector, 128 * 128), "GPT backup array mismatch");
        int p = 2 * Sector;
        Require(Equal(image, p, EspType.ToByteArray(), 0, 16) && Equal(image, p + 16, PartitionId.ToByteArray(), 0, 16) &&
            R64(image, p + 32) == EspStart && R64(image, p + 40) == EspEnd && R64(image, p + 48) == 0, "ESP type/bounds/attributes");
        for (int i = p + 128; i < p + 128 * 128; ++i) Require(image[i] == 0, "Unexpected additional GPT partition");
        int v = EspStart * Sector;
        Require(R16(image, v + 510) == 0xaa55 && R16(image, v + 11) == Sector && image[v + 13] == 1 &&
            R16(image, v + 14) == Reserved && image[v + 16] == 2 && R16(image, v + 17) == 0 &&
            R16(image, v + 19) == 0 && image[v + 21] == 0xf8 && R16(image, v + 22) == 0 &&
            R32(image, v + 28) == EspStart && R32(image, v + 32) == EspSectors && R32(image, v + 36) == FatSectors &&
            R16(image, v + 40) == 0 && R16(image, v + 42) == 0 && R32(image, v + 44) == 2 &&
            R16(image, v + 48) == 1 && R16(image, v + 50) == 6 && Clusters >= 65525 &&
            (Clusters + 2) * 4 <= FatSectors * Sector, "FAT32 BPB/geometry");
        Require(Equal(image, v, image, v + 6 * Sector, 3 * Sector), "FAT32 backup boot/FSInfo");
        int info = v + Sector;
        Require(R32(image, info) == 0x41615252 && R32(image, info + 484) == 0x61417272 &&
            R32(image, info + 508) == 0xaa550000, "FAT32 FSInfo signatures");
        int fat = (EspStart + Reserved) * Sector;
        Require(R32(image, fat) == 0x0ffffff8 && R32(image, fat + 4) == 0x0fffffff &&
            Equal(image, fat, image, fat + FatSectors * Sector, FatSectors * Sector), "FAT mirrors/reserved entries");
        Reader reader = new Reader(image); reader.Directory(2, "/", 0); reader.Allocation();
        string[] paths = initramfs == null ?
            new string[] {"/EFI/BOOT/BOOTX64.EFI", "/boot/seyrix-kernel.elf", "/limine.conf"} :
            new string[] {"/EFI/BOOT/BOOTX64.EFI", "/boot/seyrix-kernel.elf", "/limine.conf", "/boot/initramfs.sxr"};
        byte[][] expected = initramfs == null ? new byte[][] {efi, kernel, config} : new byte[][] {efi, kernel, config, initramfs};
        Require(reader.Files.Count == paths.Length, "Unexpected/missing boot files");
        for (int i = 0; i < paths.Length; ++i) {
            byte[] contents;
            Require(reader.Files.TryGetValue(paths[i], out contents), "Missing image file: " + paths[i]);
            Require(contents.Length == expected[i].Length && Equal(contents, 0, expected[i], 0, contents.Length),
                "Boot file differs from input: " + paths[i]);
        }
        Require(efi.Length > 64 && efi[0] == 'M' && efi[1] == 'Z', "UEFI loader is not PE");
        int pe = (int)R32(efi, 60);
        Require(pe >= 64 && pe <= efi.Length - 94 && R32(efi, pe) == 0x4550 && R16(efi, pe + 4) == 0x8664 &&
            R16(efi, pe + 24) == 0x20b && R16(efi, pe + 92) == 10, "Loader is not an x64 PE32+ EFI application");
        Require(kernel.Length > 64 && R32(kernel, 0) == 0x464c457f && kernel[4] == 2 && R16(kernel, 18) == 62,
            "Kernel is not x86-64 ELF");
        if (initramfs != null) {
            Require((allowInertInitramfs && IsInertInitramfs(initramfs)) ||
                (initramfs.Length >= 8 && R32(initramfs, 0) == 0x31525853), "Initramfs is neither SXR1 nor the permitted inert placeholder");
        }
        string configuration = Encoding.UTF8.GetString(config);
        Require(configuration.Contains("protocol: limine") && configuration.Contains("boot():/boot/seyrix-kernel.elf"),
            "Limine config does not select the image kernel");
    }
}
