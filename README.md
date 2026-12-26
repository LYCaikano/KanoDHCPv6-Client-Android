# KanoDHCPv6

基于 Root 的 Android 低功耗无感 DHCPv6 客户端，支持 Magisk / KernelSU / APatch（Android 8.0+）。

## 特性

- **无感自动协商**：自动感知路由通告（RA `M/O/A` 标志），按需获取有状态 IPv6 地址（`IA_NA`）、前缀委派（`IA_PD`）与 DNS；在 SLAAC 已就绪或纯 IPv4 网络下自动休眠。
- **零轮询低功耗**：原生 C++20 守护进程基于 `epoll + timerfd + NETLINK_ROUTE` 事件驱动，空载 0% CPU 占用。
- **无损零残留**：地址通过内核生命周期（`valid_lft` / `preferred_lft`）托管，自动避开 VPN 与虚拟网卡；关闭或卸载时自动释放租约并清理运行状态。
- **现代界面**：Material 3 动态取色界面，支持通知栏快捷设置磁贴与锁屏前开机自启。

## 使用

- **常规模式（推荐）**：直接安装 Release APK，在 Root 管理器中授予超级用户权限后开启开关即可。
- **模块模式（可选）**：针对重度限制后台自启的系统，可在 Magisk / KernelSU / APatch 中刷入配套模块包。

## 构建

```bash
# 构建 Release APK
./gradlew assembleRelease

# 构建配套 Magisk / KernelSU 模块包
./gradlew packageMagiskModule
```
