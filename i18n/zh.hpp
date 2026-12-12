#pragma once
// Florinida FR 汉化层。
//
// 界面上的每一句话都还是源码里那句英文，只是外面套了一层查表：
//     ZW(L"Request driver's license")
// 表里有就把中文递出去，没有就原样递英文。所以漏译只会显示英文，不会出现空白、
// 省略号或者 key 名，也不会因为某条词没收录而崩。
//
// 关掉汉化看英文原版：设环境变量 FLORINIDA_ZH=0 再启动游戏。

namespace zh {
// nullptr 原样返回；查不到原样返回英文。
const wchar_t* tr(const wchar_t* english);
// 汉化是否开着（FLORINIDA_ZH=0/off/no 关）。
bool enabled();
}  // namespace zh

#define ZW(text) ::zh::tr(text)