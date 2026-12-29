# Contributing / 参与开发

Issues and pull requests are welcome. A small reproducible case with its expected result is the most useful starting point.

1. Build and run the command tests from [README.md](README.md).
2. For changes to native paths, also run the graphics and compute models with an external Maleoon include directory. State which checks ran, which platform you used and whether real hardware was involved.
3. Test failure and retry behavior. A timeout must keep submitted work alive. A failed command list must leave no partial submission.
4. Keep the library independent of individual applications. Use original test inputs. Keep device-specific settings, assets, executable packages, vendor headers, private addresses, account details, signing files and real caches out of the repository.
5. Document the origin and license of any proposed dependency. Do not include material that you cannot redistribute.

欢迎提交问题或 PR。请附自写的最小复现、预期结果和实际结果。修改原生路径时请分别说明主机测试和真机验证范围，检查提交失败、超时重试和资源释放。公共库应能脱离具体应用编译。请勿提交游戏数据、私有接口表、厂商头文件、安装包、实际缓存和签名材料。
