/*
* Copyright (C) 2026 Unreal Core
* Условия использования указаны в файле LICENSE.md в корне проекта.
*/

// Единственная единица трансляции для сборки Asio как отдельной библиотеки
// (dll/so). Аналог upstream-файла src/asio.cpp, которого нет в поставляемом
// наборе (там только заголовки в include/).
//
// asio/impl/src.hpp сам выставляет ASIO_SOURCE: под MSVC вместе с ASIO_DYN_LINK
// это даёт __declspec(dllexport) для символов с ASIO_DECL. У потребителей
// тот же ASIO_DYN_LINK превращает их в __declspec(dllimport).
//
// SSL-часть (asio/ssl/impl/src.hpp) здесь не собирается — для неё нужен
// отдельный TU и OpenSSL.

#include "asio/impl/src.hpp"
