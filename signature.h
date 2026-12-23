#pragma once
#include <QByteArray>
#include <QCryptographicHash>
#include <QList>

// Whether the owner of the release key wrote this text: RSA with SHA-256 (PKCS #1 v1.5, exponent 65537),
// as "openssl dgst -sha256 -sign" makes it. Qt has no such check of its own.
namespace Signature {
inline const char *const ReleaseKey = // the modulus; its private half is only with the author, see sign-release.sh
    "9l10lTjavgBJrWAKAPKWDufJ1BX4uWG2AxV/zMjg4oSs5/GDvyqhK4/x++jdNoKRNLLxRbayp96vufDqqP47/H17SB/eoy1NSmgPeGXOy7bFrRjQdr3/7UYSp6CjxvmnmGuhrXqLTCLbgm1uTUHWYQhONNW1tpRjkd4reQ44WdON2noz5uJkGj1zDk9T+W4Z8N+P0injTcjwlz3xfc6DyX/GmNuJywuHxAkrJqQ6jU0We9eK56zclg4tMwflf46rwBbV3Cj07VNRbGJRG6NIydQpLOvlVMdMNuN81BeKY6ZuI9SPxMZ+wYLokpaFHACU9zItJc71+/ILooFBnCnPcj86kQM1RoHxJyQkK5n6ArY/HxzOyPzb1J00tJLr3o2lYaUqUjaMu0Bnf76vGqX4Q3l0bkVDVZm9SAGcBeZgICju7uGYd8aHp5z1eBKT5CA1j2LUr8EEuNkUSWRlTnoDByg/tqy0Skj1Lhl/eZ5pOQuUB5fIX4fF4oW28rTs1Aqb";

using Number = QList<quint32>; // the lowest digit first, one spare digit on top
inline Number number(const QByteArray &bytes) {
    Number r(bytes.size() / 4 + 1, 0);
    for (qsizetype i = 0; i < bytes.size(); ++i) r[i / 4] |= quint32(quint8(bytes[bytes.size() - 1 - i])) << (i % 4 * 8);
    return r;
}
inline void addModulo(Number &a, const Number &b, const Number &n) { // both are below n
    quint64 carry = 0;
    for (qsizetype i = 0; i < n.size(); ++i, carry >>= 32) a[i] = quint32(carry += quint64(a[i]) + b[i]);
    Number less = a;
    qint64 borrow = 0;
    for (qsizetype i = 0; i < n.size(); ++i, borrow >>= 32) less[i] = quint32(borrow += qint64(a[i]) - n[i]);
    if (!borrow) a = less;
}
inline Number multiplyModulo(const Number &a, const Number &b, const Number &n) {
    Number r(n.size(), 0);
    for (qsizetype bit = n.size() * 32; bit-- > 0;) {
        addModulo(r, Number(r), n);
        if (a[bit / 32] >> (bit % 32) & 1) addModulo(r, b, n);
    }
    return r;
}
inline bool genuine(const QByteArray &text, const QByteArray &signature, const QByteArray &modulus) {
    if (modulus.size() < 256 || modulus.size() % 4 || signature.size() != modulus.size() || signature >= modulus) return false;
    const QByteArray tail = QByteArray::fromHex("003031300d060960864801650304020105000420") + QCryptographicHash::hash(text, QCryptographicHash::Sha256);
    const QByteArray expected = QByteArray("\0\1", 2) + QByteArray(modulus.size() - 2 - tail.size(), '\xff') + tail;
    const Number n = number(modulus), s = number(signature);
    Number r = s;
    for (int i = 0; i < 16; ++i) r = multiplyModulo(r, r, n);
    return multiplyModulo(r, s, n) == number(expected); // all of it, the padding too
}
}
