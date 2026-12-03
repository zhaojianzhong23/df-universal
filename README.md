# DF Universal

一个**独立的** Android 提权 APP，包名 `df.root.universal`，和你现有的 `df.root`（DFRoot）**完全并存、互不干扰**。

它 = DFRoot 的通用 exploit（DirtyFrag / CVE-2026-43284）+ **KSU-Universal**（一个 ko 内置五家管理器身份，运行时切换）。

> 你原来的 dfroot 一个字没动。这是全新工程。

---

## 一、它和你现在 dfroot 的区别

| | 你的 dfroot（df.root） | DF Universal（df.root.universal） |
|---|---|---|
| 内核 ko | 每家管理器各一份 ko | **一个 universal ko，内置 5 家 profile** |
| 管理器 | 从已装管理器借 ksud | 同样从已装管理器借 ksud（**不内置 APK**） |
| 切换管理器 | 重新提权、换 ko | 下拉选一家 → 写 `/proc/kernelsu_manager`，**ko 不换** |
| 提权 exploit | DirtyFrag | DirtyFrag（同一套） |
| 支持 KMI | 8 个 | 8 个（每个 KMI 编两份 ko） |

**核心卖点**：一个 ko 顶五家，选谁谁拿 root 管理权，换管理器不重刷 ko。

---

## 二、五家 profile 与能不能用

universal ko 的静态身份表（写在 ko 里）：

| profile | 包名 | version_code | feature_max |
|---|---|---|---|
| KernelSU | `me.weishu.kernelsu` | 32707 | 7 |
| KernelSU-Next | `com.rifsxd.ksunext` | 33442 | 10004 |
| BakaSU | `com.resukisu.resukisu` | 35257 | 7 |
| SukiSU | `com.sukisu.ultra` | 41140 | 10004 |
| FinaSU | `me.yuki.fina` | 33168 | 11 |

**两道硬门槛**，决定你装的管理器能不能当主管理器：

1. **UAPI 必须 = 6**。universal ko 报 uapi 6。uapi 5 的 ksud（官方 KernelSU、KSU-Next）会报 `UAPI version mismatch`。APP 的下拉列表已经自动过滤掉 uapi 5 的管理器（读 `libksud.so` 里的 `(uapi: N)` 标记）。
2. **v2 证书必须匹配 ko 里的表**。实测各家官方 APK 证书跨版本稳定，全部对得上：

   | 管理器 | 证书 | 结论 |
   |---|---|---|
   | BakaSU | `0x377` | ✅ |
   | SukiSU | `0x35c` | ✅ |
   | FinaSU | `0x2cc` | ✅ |
   | KernelSU-Next | `0x3e6` | ✅（但 uapi 可能是 5，见上） |
   | KernelSU 官方 | `0x33b` | ✅（但 uapi 多为 5） |

   ⚠️ **三星定制版 ksumgr（samsung-v2.2，证书 `0x30c`）对不上 ko 表的 `0x33b`** —— 选它当主管理器会切换失败。所以你手机里那份三星版 kernelsu 用不了；**用 BakaSU / FinaSU / SukiSU 最稳**。

**结论**：装上 BakaSU 或 FinaSU 或 SukiSU，打开 DF Universal 下拉选它，提权即可。

---

## 三、怎么用（日常）

前提：手机上先装好一个 **uapi 6 的 KernelSU 系管理器**（BakaSU / FinaSU / SukiSU 任一），它自带 `libksud.so`。

1. 安装 DF Universal APK
2. 打开 App → 下拉选一个管理器（列表只显示 uapi 6 的）
3. 点提权按钮
4. 几秒后该管理器自动弹出，已有 root

背后发生的事（你不用管）：

```
exploit (DirtyFrag) 拿临时 root
  → insmod 引导 ko dfroot-{KMI}.ko（关 SELinux / patch DEFEX / 起 bootstrap）
  → bootstrap：insmod ksu-universal-{KMI}.ko（装 KSU hook）
  → 借选中管理器的 libksud.so，late-load 起 su daemon
  → 写 /proc/kernelsu_manager：包名 + uid + APK路径   ← 决定谁当主
  → force-stop 并重启管理器，让它重读新 profile
```

**换管理器**：重新打开 App 下拉选另一家、再提权一次即可（ko 不重编）。真正的"运行中秒切"需要管理器侧配合写 `/proc/kernelsu_manager`，属于进阶玩法，见第五节。

---

## 四、工程结构

```
df-universal-app/
├── lkm/                          # 引导 ko 源码（DFRoot，路径已改 df.root.universal）
│   └── dfroot.c
├── patches/
│   └── samsung-kdp-defex-port.patch   # 三星 KDP/DEFEX/RKP 兼容层
├── app/src/main/
│   ├── java/df/root/universal/
│   │   ├── ExploitRunner.java   # exploit 调度 + KMI 检测 + ko staging + uapi 过滤
│   │   ├── MainActivity.java    # 管理器下拉选择
│   │   ├── BootReceiver.java / Settings*.java / IReporter.java
│   ├── jni/
│   │   ├── exp.c / libcxx.S / elf_parser.c / splicehelper.c   # DirtyFrag exploit
│   │   ├── bootstrap.c          # 改写：insmod universal ko + 写 /proc/kernelsu_manager
│   │   ├── ko/dfroot-{KMI}.ko   # 引导 ko ×8（.incbin 嵌进 exploit）
│   │   └── CMakeLists.txt
│   └── assets/ko/ksu-universal-{KMI}.ko   # universal ko ×8（Java 按 KMI stage）
└── .github/workflows/build.yml   # 多 KMI 矩阵：每个 KMI 编两份 ko → 打 APK
```

**为什么是两份 ko**：universal ko 只装 KSU hook，自己不关 SELinux、不起 bootstrap。所以必须先由引导 ko（dfroot.ko，exploit 直接 insmod）关 SELinux/patch DEFEX 并拉起 bootstrap，bootstrap 再 insmod universal ko。这是 DFRoot 的标准两层结构。

---

## 五、KMI 与 vermagic（重要）

ko 和内核是**绑死**的。8 个 KMI 的 ko 都由 CI 在对应 DDK 容器里真编，不是复制品：

```
android12-5.10  android13-5.10  android13-5.15  android14-5.15
android14-6.1   android15-6.6   android16-6.12  android17-6.18
```

- APP 运行时读 `uname` + Android 版本算出 KMI（`ExploitRunner.detectKmi()`），stage 对应那份 ko。
- 每份 ko 的 vermagic 由 DDK 的 kdir 决定。**同 KMI 但不同厂商/固件的 vermagic 可能不同** —— 如果 insmod 报 `Invalid module format`，说明这份通用 ko 的 vermagic 和你设备对不上，需要针对你的 `uname -r` 重编（见下）。
- 仓库里 `app/src/main/assets/ko/ksu-universal-android15-6.6.ko` 和 `jni/ko/dfroot-android15-6.6.ko` 是**针对 S25U 固件 `6.6.77-android15-8-2755199-abogkiS9380ZCS9BZB2-4k` 编的**，vermagic 逐字节匹配，S25U 直接可用。其余 7 个 KMI 当前是本地占位（同样的 S25U 版），**以 CI 真编的为准**。

**针对特定固件重编**（比如你换了固件）：

```sh
KERNEL_RELEASE="$(adb shell uname -r)" ./build-kernel.sh android15-6.6
```

（脚本在 `/workspace/ksu-universal-build/build-kernel.sh`，会改 utsrelease.h 并重编 universal ko；引导 ko 同理用 `lkm/Makefile` 指定 KDIR 重编。）

---

## 六、落地到 GitHub

1. 新建一个空仓库（比如 `df-universal`）
2. 把本目录全部内容 push 上去
3. 配一个 Release 签名 secret：`KEYSTORE`（base64）、`KEYSTORE_PASSWORD`、`KEY_ALIAS`、`KEY_PASSWORD`
4. push 后 GitHub Actions 自动编 8×2 个 ko + 打 APK，在 Artifacts / Release 里下载

debug 构建不需要签名 secret：把 `workflow_dispatch` 触发后改跑 `assembleDebug` 即可。

---

## 七、已知边界 / 风险

- **未真机验证**：所有结论来自代码和证书实测，ko 没在真机 insmod 过。第一次建议开 `logcat`，看 `/dev/dfm*` `/dev/dfku*` 标记定位到哪一步。
- **三星版 KernelSU 用不了**：证书 `0x30c` 不匹配 ko 表 `0x33b`，且多为 uapi 5。用 BakaSU/FinaSU/SukiSU。
- **uapi 5 的管理器被过滤**：官方 KernelSU / KSU-Next 若自带 uapi 5 的 ksud，下拉里不会出现。
- **滚动更新风险**：某天 BakaSU 把 uapi 升到 7，universal ko 报 6 就不匹配了 —— 那时需要重编 ko 改 uapi。
- **体积**：8 份 universal ko（每份 5.7M）+ 8 份引导 ko，APK 约 50M+。这是"多 KMI 全打包"的代价，和官方 DFRoot 一致。
