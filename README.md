# 基于老王电子gd32e230带屏小板的动图播放器

测试视频：[BV14EKB6KE54](https://www.bilibili.com/video/BV14EKB6KE54)

## 鸣谢：
[BA4IHS/GD32E230-LaoWang](https://github.com/BA4IHS/GD32E230-LaoWang)

原项目README：[README_orig.md](README_orig.md)，对原项目进行了大量的breaking change，仅供参考

[lecram/gifdec](https://github.com/lecram/gifdec)

图片转码器使用的单文件gif库

## 实现的功能

- 动图的转码与播放，比较适合播放帧间差异小的各种动漫大头表情包，可以一次塞十一二张进去
- 可通过i2c地址0x11(7bit)读写几个特定寄存器（详见代码）达到：
    - 暂停/播放，上一张下一张，图包轮播和单图轮播
    - 255级背光亮度动态调整
    - 进入下载模式，可以通过ch341a等下载器热更新图包

## 目录说明：

- ImgGenerator: 图片转码和包装格式生成，详见目录内Readme
- Project: 下位机源码
- Schematic: 原项目逆向出的原理图，可供参考

## 注意

1. 与原项目不同，本项目使用vscode+eide+openocd开发，keil的工程文件是历史遗留，大概率不能直接拿来编译，想用keil的话估计得自己调一调文件路径、编译器设置啥的
2. 克隆仓库后需要`git submodule update --init --recursive`拉取上游gifdec库。
