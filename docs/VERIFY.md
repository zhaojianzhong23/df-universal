# 构建校验（安全闸门）

这个仓库里 8 个 KMI × 2 套 ko 共 16 个文件，很容易出现「文件名对、内容错」的情况。
`scripts/verify-ko.sh` 就是为此存在的。

## 它查什么

| # | 检查 | 拦的是什么 |
|---|---|---|
| 1 | 16 个文件存在且非空 | 误删、空文件 |
| 2 | 同一族内 **sha256 两两不同** | 8 份 ko 其实是同一个文件复制 8 份 |
| 3 | 每份 ko 的 `vermagic` 与自己 KMI 对齐 | 拿 S25U 的 6.6 ko 冒充 5.15 / 6.12 |
| 4 | universal ko 内含 5 家管理器包名 | profile 表被裁，切管理器必失败 |

## 现状（2026-12-03 实测）

仓库里提交的 ko **没有一份是按 KMI 真编的**：

```
8 个 ksu-universal-*.ko   全部 sha256 = 752a2724…  5,965,120 B
8 个 dfroot-*.ko          全部 sha256 = 7e959af8…     10,560 B
```

随便抽一份看 vermagic：

```
app/src/main/jni/ko/dfroot-android13-5.15.ko
  → vermagic=6.6.77-android15-8-2755199-abogkiS9380ZCS9BZB2-4k
```

文件名写 5.15，内容却是 6.6 的 S25U 版。装到 5.15 设备上会 `Invalid module format`。

**所以：想出手能用的包，必须跑一次 `build.yml`（DDK 矩阵真编），它会产出 8 个 KMI 各自的 ko。**
占位 ko 只够 S25U 那一个 KMI（android15-6.6）。

## 怎么用

```sh
# 本地自检（不失败，只报告）
bash scripts/verify-ko.sh

# 提 release 前必须过（失败即退出）
bash scripts/verify-ko.sh --strict

# 顺带打印 SHA256SUMS
bash scripts/verify-ko.sh --sums
```

## 校验下载的 APK

每次 release 都附 `SHA256SUMS.txt`，里面是 16 个 ko 加 APK 本身的哈希：

```sh
sha256sum -c SHA256SUMS.txt
```

## 触发策略

| 事件 | 产物 | 需要签名 | 需要 strict |
|---|---|---|---|
| push 到 master/main | debug | 否 | 否 |
| PR | debug | 否 | 否 |
| 打 tag `v*` | release | **是** | **是** |
| 手动 dispatch 选 release | release | **是** | **是** |

release 不再用临时证书：临时证书签出来的包，下次装新版必须卸载重装（数据全丢），
而且任何人都能重签同名包冒充更新。没有 `secrets.KEYSTORE` 就直接失败。

## 密钥与权限

workflow 里引用了 `secrets.KEYSTORE`。**能 push 这个仓库的人，就能改 workflow 把密钥读出来。**

- 只给需要的人写权限，或开 branch protection
- 把 secret 放到 GitHub Environment 并加审批，避免所有分支都能取
- 换过密钥就重新发一版，旧包不再能覆盖升级
