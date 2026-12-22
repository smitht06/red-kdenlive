/*
    SPDX-FileCopyrightText: 2026 Kdenlive contributors
    SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL
*/

#include "bleepsource.hpp"
#include "bin/projectfolder.h"
#include "bin/projectitemmodel.h"
#include "core.h"

#include <KLocalizedString>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <cmath>
#include <mlt++/MltProducer.h>
#include <mlt++/MltProfile.h>

namespace {
constexpr double bleepSeconds = 60.;

QDomElement property(QDomDocument &doc, const QString &name, const QString &value)
{
    QDomElement p = doc.createElement(QStringLiteral("property"));
    p.setAttribute(QStringLiteral("name"), name);
    p.appendChild(doc.createTextNode(value));
    return p;
}
} // namespace

QString BleepSource::mltXml(const QString &soundFile, double soundSeconds, double fps)
{
    QDomDocument doc;
    QDomElement mlt = doc.createElement(QStringLiteral("mlt"));
    doc.appendChild(mlt);
    const int total = int(std::ceil(bleepSeconds * fps));
    QDomElement producer = doc.createElement(QStringLiteral("producer"));
    producer.setAttribute(QStringLiteral("id"), QStringLiteral("bleep_sound"));
    QDomElement playlist = doc.createElement(QStringLiteral("playlist"));
    playlist.setAttribute(QStringLiteral("id"), QStringLiteral("bleep"));
    if (soundFile.isEmpty()) {
        producer.appendChild(property(doc, QStringLiteral("mlt_service"), QStringLiteral("tone")));
        producer.appendChild(property(doc, QStringLiteral("frequency"), QStringLiteral("1000")));
        producer.appendChild(property(doc, QStringLiteral("level"), QStringLiteral("-12")));
        producer.appendChild(property(doc, QStringLiteral("length"), QString::number(total)));
        QDomElement entry = doc.createElement(QStringLiteral("entry"));
        entry.setAttribute(QStringLiteral("producer"), QStringLiteral("bleep_sound"));
        entry.setAttribute(QStringLiteral("in"), QStringLiteral("0"));
        entry.setAttribute(QStringLiteral("out"), QString::number(total - 1));
        playlist.appendChild(entry);
    } else {
        const int frames = std::max(1, int(std::lround(soundSeconds * fps)));
        producer.appendChild(property(doc, QStringLiteral("mlt_service"), QStringLiteral("avformat")));
        producer.appendChild(property(doc, QStringLiteral("resource"), soundFile));
        producer.appendChild(property(doc, QStringLiteral("video_index"), QStringLiteral("-1")));
        const int repeats = int(std::ceil(double(total) / frames));
        for (int i = 0; i < repeats; ++i) {
            QDomElement entry = doc.createElement(QStringLiteral("entry"));
            entry.setAttribute(QStringLiteral("producer"), QStringLiteral("bleep_sound"));
            entry.setAttribute(QStringLiteral("in"), QStringLiteral("0"));
            entry.setAttribute(QStringLiteral("out"), QString::number(frames - 1));
            playlist.appendChild(entry);
        }
    }
    mlt.appendChild(producer);
    mlt.appendChild(playlist);
    QDomElement tractor = doc.createElement(QStringLiteral("tractor"));
    tractor.setAttribute(QStringLiteral("id"), QStringLiteral("bleep_tractor"));
    QDomElement track = doc.createElement(QStringLiteral("track"));
    track.setAttribute(QStringLiteral("producer"), QStringLiteral("bleep"));
    tractor.appendChild(track);
    mlt.appendChild(tractor);
    return doc.toString();
}

QString BleepSource::binClipFor(const QString &soundFile)
{
    auto model = pCore->projectItemModel();
    const double fps = pCore->getCurrentFps();
    double seconds = 0.;
    if (!soundFile.isEmpty()) {
        Mlt::Producer sound(pCore->getProjectProfile(), soundFile.toUtf8().constData());
        if (!sound.is_valid() || sound.get_playtime() <= 0) {
            return QString();
        }
        seconds = sound.get_playtime() / fps;
    }
    // Not the project cache: cleaning it would break saved projects, and unsaved projects have none
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    if (!dir.mkpath(QStringLiteral("bleeps")) || !dir.cd(QStringLiteral("bleeps"))) {
        qWarning() << "Bleep: no cache folder" << dir.absolutePath();
        return QString();
    }
    const QString name =
        soundFile.isEmpty()
            ? QStringLiteral("bleep-tone.mlt")
            : QStringLiteral("bleep-%1.mlt").arg(QString::fromLatin1(QCryptographicHash::hash(soundFile.toUtf8(), QCryptographicHash::Md5).toHex().left(12)));
    const QString path = dir.absoluteFilePath(name);
    const QByteArray xml = mltXml(soundFile, seconds, fps).toUtf8();
    QFile file(path);
    if (!file.exists() || (file.open(QIODevice::ReadOnly) && file.readAll() != xml)) {
        file.close();
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(xml) != xml.size()) {
            qWarning() << "Bleep: cannot write" << path;
            return QString();
        }
    }
    file.close();
    const QStringList existing = model->getClipByUrl(QFileInfo(path));
    if (!existing.isEmpty()) {
        return existing.first();
    }
    Fun undo = []() { return true; };
    Fun redo = []() { return true; };
    QString folderId = model->getFolderIdByName(i18n("Bleeps"));
    if (folderId.isEmpty() && !model->requestAddFolder(folderId, i18n("Bleeps"), model->getRootFolder()->clipId(), undo, redo)) {
        folderId = model->getRootFolder()->clipId();
    }
    auto producer = std::make_shared<Mlt::Producer>(pCore->getProjectProfile(), "xml", path.toUtf8().constData());
    if (!producer->is_valid()) {
        qWarning() << "Bleep: invalid producer" << path;
        return QString();
    }
    QString id;
    if (!model->requestAddBinClip(id, producer, folderId, undo, redo)) {
        qWarning() << "Bleep: cannot add bin clip" << path;
        return QString();
    }
    return id;
}
