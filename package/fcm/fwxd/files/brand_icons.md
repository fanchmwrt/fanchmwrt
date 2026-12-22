# 终端品牌和系统图标

`fwxd` 将 `brand_icons/*.png` 安装到 `/www/luci-static/resources/brand_icons/`。LuCI 使用本地文件，终端页面无需访问外部站点。

图标按原比例导出为 50×50 像素的透明 PNG。文件名使用品牌标识的小写形式。Redmi 统一归入 Xiaomi，旧接口返回的 Redmi 也使用 `xiaomi.png`。Honor 与 Huawei 共用 `huawei.png`，酷开随 OUI 映射使用 `skyworth.png`。Apple 的内核识别与 OUI 识别共用 `apple.png`。

新增图标时，同步更新终端列表和应用过滤共用的 [fwx-client-identity.js](../../luci-app-fwx-resources/htdocs/luci-static/resources/fwx-client-identity.js) 和手机端 [details.js](../../luci-theme-fanchmwrt/htdocs/luci-static/resources/fanchmwrt/mobile/terminal/details.js) 中的图标列表。横向标识放入 `wordmarks`，方形标识按原比例居中。暗色模式中联想和乐橙保留原色。

终端品牌未知时，LuCI 根据已识别的系统显示 Android 或 Windows 图标。没有对应图标时保留字母头像。

| 文件 | 品牌或设计者 | 原图来源 |
| --- | --- | --- |
| `android.png` | Google | [Android_robot_head.svg](https://commons.wikimedia.org/wiki/File:Android_robot_head.svg) |
| `apple.png` | Rob Janoff | [Apple_logo_black.svg](https://commons.wikimedia.org/wiki/File:Apple_logo_black.svg) |
| `changhong.png` | 长虹 | [Changhong.svg 中文标识](https://en.wikipedia.org/wiki/File:Changhong.svg) |
| `dahua.png` | 大华 | [Dahua_Technology_logo.svg](https://commons.wikimedia.org/wiki/File:Dahua_Technology_logo.svg) |
| `edifier.png` | 漫步者 | [Edifier_logo.png 英文标识](https://commons.wikimedia.org/wiki/File:Edifier_logo.png) |
| `ezviz.png` | 萤石 | [萤石官网图形标识](https://mfs.ys7.com/mall/c3c0d060e2d402aa2405259276a7a1db.svg) |
| `google.png` | Google | [Google_Favicon_2025.svg](https://commons.wikimedia.org/wiki/File:Google_Favicon_2025.svg) |
| `haier.png` | 海尔 | [Haier_logo.svg](https://commons.wikimedia.org/wiki/File:Haier_logo.svg) |
| `hikvision.png` | 海康威视 | [Hikvision_logo.svg](https://commons.wikimedia.org/wiki/File:Hikvision_logo.svg) |
| `hisense.png` | 海信 | [Hisense.svg](https://commons.wikimedia.org/wiki/File:Hisense.svg) |
| `huawei.png` | Huawei | [Huawei_Standard_logo.svg](https://en.wikipedia.org/wiki/File:Huawei_Standard_logo.svg) |
| `iflytek.png` | 科大讯飞 | [IFlytek_logo.png 图形标识](https://commons.wikimedia.org/wiki/File:IFlytek_logo.png) |
| `imou.png` | 乐橙 | [Imou 官网橙色标识](https://static-website.imou.com/2e28bfa8429aa649f84f3ef8bed7028f.png) |
| `iqoo.png` | iQOO | [IQOO_logo.svg](https://commons.wikimedia.org/wiki/File:IQOO_logo.svg) |
| `konka.png` | 康佳 | [Konka_logo.svg](https://en.wikipedia.org/wiki/File:Konka_logo.svg) |
| `lenovo.png` | 联想 | [Lenovo (2015).svg](https://commons.wikimedia.org/wiki/File:Lenovo_%282015%29.svg) |
| `oneplus.png` | OnePlus | [OP_LU_Reg_1L_RGB_red_copy-01.svg](https://commons.wikimedia.org/wiki/File:OP_LU_Reg_1L_RGB_red_copy-01.svg) |
| `oppo.png` | OPPO | [OPPO_LOGO_2019.svg](https://commons.wikimedia.org/wiki/File:OPPO_LOGO_2019.svg) |
| `realme.png` | realme | [Realme-realme-_logo_box-RGB-01_with_out_back_ground.svg](https://commons.wikimedia.org/wiki/File:Realme-realme-_logo_box-RGB-01_with_out_back_ground.svg) |
| `samsung.png` | Samsung | [Samsung_wordmark.svg](https://commons.wikimedia.org/wiki/File:Samsung_wordmark.svg) |
| `skyworth.png` | 创维 | [Logo_Skyworth.svg](https://commons.wikimedia.org/wiki/File:Logo_Skyworth.svg) |
| `sony.png` | 索尼 | [Sony_logo.svg](https://commons.wikimedia.org/wiki/File:Sony_logo.svg) |
| `tcl.png` | TCL | [Logo_of_the_TCL_Corporation.svg](https://commons.wikimedia.org/wiki/File:Logo_of_the_TCL_Corporation.svg) |
| `tmall.png` | 天猫 | [Tmall_logo.svg](https://commons.wikimedia.org/wiki/File:Tmall_logo.svg) |
| `tmallgenie.png` | 天猫精灵 | [Tmall_Genie_logo.png 点阵猫头](https://en.wikipedia.org/wiki/File:Tmall_Genie_logo.png) |
| `ugreen.png` | 绿联 | [UGREEN_wordmark.png](https://commons.wikimedia.org/wiki/File:UGREEN_wordmark.png) |
| `vivo.png` | Vivo | [Vivo_(China)_logo.svg](https://commons.wikimedia.org/wiki/File:Vivo_%28China%29_logo.svg) |
| `windows.png` | Microsoft / OAOV | [Windows_logo_-_2021.svg](https://commons.wikimedia.org/wiki/File:Windows_logo_-_2021.svg) |
| `xiaodu.png` | 小度 | [小度全屋智能官网彩色图形标识](https://smarthome.baidu.com/advantage) |
| `xiaomi.png` | Xiaomi | [Xiaomi_logo_(2021-).svg](https://commons.wikimedia.org/wiki/File:Xiaomi_logo_%282021-%29.svg) |
| `yi.png` | 小蚁 | [YI Technology 官网标识](https://www.yitechnology.com/YI-logo-red.png) |

The Android robot is reproduced from work created and shared by Google and used according to terms described in the [Creative Commons 3.0 Attribution License](https://creativecommons.org/licenses/by/3.0/).
