// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QDataStream>

namespace fs::opening_mesh {
// One read-only frame: exact refined positions, indexed triangles and creases.
inline constexpr quint32 magic=0x46534f4d;
inline constexpr quint32 version=1;
inline constexpr quint32 maxItems=5000000;
inline constexpr qsizetype maxBytes=64*1024*1024;

inline void configure(QDataStream& stream){
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
}
}
