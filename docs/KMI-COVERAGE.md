# KMI 覆盖与补齐

这个包里 8 个 KMI × 2 套 ko = 16 个文件，但目前**只有 1 个 KMI 是真的**。
其余是同一份文件复制出来的占位。装机前必须确认自己那台在不在"真编"那一格。

## 现状（2026-12-03 实测）

| KMI | dfroot loader | ksu-universal | 状态 |
|---|---|---|---|
| `android15-6.6` | 10,560 B | 5,965,120 B | **真编**，vermagic `6.6.77-android15-8-…-S9380ZCS9BZB2-4k` |
| 其余 7 个 | 10,560 B（同一份） | 5,965,120 B（同一份） | **占位** |

同一族内 sha256 全相同：

```
8 × dfroot-*.ko        → 7e959af8…   10,560 B
8 × ksu-universal-*.ko → 752a2724…  5,965,120 B
```

文件名写 5.15 的那份，`vermagic` 实际是 `6.6.77-android15`。
装到 5.15 设备上就是 `Invalid module format`。

## 你的两台机器对应哪一格

| 设备 | 内核 | KMI | 现状 |
|---|---|---|---|
| S25U（SM-S9380） | 6.6.77 | `android15-6.6` | ✔ 已有真件 |
| S23U（SM-S9180） | 5.15.189 | `android13-5.15` | ✘ 需补 |

**S23U 为什么是 `android13-5.15` 而不是 `android14-5.15`：**
KMI 在机型出厂时冻结，之后升 Android 版本也不改。S23U 出厂是 Android 13 + 5.15，
vermagic 一直带 `android13-5.15`。佐证是 v10 包里那份 S23U 真编 ko：

```
vermagic=5.15.202-android13-5.15.202_r00-dirty
```

## 怎么补

只能走 CI，本地补不了——需要 DDK 容器里的 arm64 内核头
（`ghcr.io/ylarod/ddk-min:<KMI>-20260828`），本机没有 docker / wsl / 交叉工具链。

### 只补 S23U

Actions → **Build DF Universal** → Run workflow：

```
kmis:      android13-5.15
with_apk:  false
```

跑完在 artifact 里拿 `ko-android13-5.15`，内含：

```
out-dfroot-android13-5.15.ko
out-universal-android13-5.15.ko
SHA256-android13-5.15.txt
```

### 两台一起补

```
kmis:      android13-5.15,android15-6.6
with_apk:  true      # 顺带出 APK
```

### 全部 8 个

`kmis` 留空即可。8 个并行，每个约 10–20 分钟。

## CI 里加了哪些闸门

每个 KMI 编完立刻断言，不过就 fail，不会等到装机才发现：

| 检查 | 拦的是什么 |
|---|---|
| loader `vermagic` = `<rel>.x` 且含 `<api>` | 拿 6.6 冒充 5.15 |
| universal `vermagic` 同上 | 同上 |
| 5 家管理器包名齐全 | profile 表被裁，切换失败 |
| 含 `kernelsu_manager` | 切换用的 proc 节点被裁掉 |
| 含 `kdp_assign_pgd` / `prepare_ro_creds` / `task_defex_enforce` | 三星适配层没编进去 |
| `__versions` 段为空 | 绑了符号 CRC，换小版本加载失败 |

另外 `KDIR` 路径是**探测**的，不是写死的：不同 DDK 镜像把 kdir 放在
`/opt/ddk/kdir/…` 或 `/work/kdir/…`，写死会直接找不到。

## 5.15 这条路上两个已知不确定

这两条编译期验证不了，只能上 S23U 实测。

### 1. `kdp_assign_pgd` 的签名假设

补丁里是：

```c
typedef void (*kdp_assign_pgd_t)(struct task_struct *task);
```

这是照 6.6 写的。5.15 上三星同名函数的参数有没有可能不同（比如收 `struct mm_struct *`）？
符号是运行时用 kallsyms 解析的，所以**编译一定过**；签名不对会在调用时崩，不是编不出来。

缓解依据：S23U 上 finasu 1.8.0 已经在跑，用的就是同一批三星符号
（`kdp_assign_pgd` / `prepare_ro_creds` / `task_defex_enforce` 都在 5.15.189 的符号表里），
说明**名字**对得上。签名是否一致仍需实机确认。

### 2. hook 走哪条路

S23U 的 finasu 是 **Tracepoint Syscall Redirect**（不是 dispatcher）。
universal ko 的 hook 选路能不能在 5.15 落成，同样只能上机看。

## 拿到 ko 之后怎么判成功

```bash
# 1. 模块真的加载了
dmesg | grep -iE "KernelSU version|kernelsu"

# 2. 切换节点在
ls -l /proc/kernelsu_manager

# 3. 授权能用
su -c id
```

三条都过才算成立。任何一条不过，先看 `dmesg` 里的 `Samsung KDP` / `DEFEX` / `falling back`。

## 三条别做的事

1. **别把 6.6 的 ko 装到 S23U**。vermagic 不匹配，除非走 ksud 的跨版本替换，
   而 universal 这条链不保证有那层替换。
2. **别把占位 ko 当真件打包**。`build-apk.yml` 的 strict 闸门就是拦这个的。
3. **别在主力机上做第一次验证**。5.15 这条路径上游只编过 6.12 / 6.18，
   5.15 是新增路径，未真机验证。
