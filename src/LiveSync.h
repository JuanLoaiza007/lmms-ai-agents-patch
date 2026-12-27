/*
 * LiveSync.h - keeps the open song and the files of a modular project in step
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef LIVE_SYNC_H
#define LIVE_SYNC_H

#include <QObject>
#include <QTimer>

#include "ModularProject.h"

class QDomElement;
class Track;


//! A person edits in LMMS while an agent edits the files of the same project.
//!
//! When a file changes, only the blocks, knobs or tracks that differ change in the open
//! song, and they can be undone. Saving first takes what is new in the files. If both
//! changed the same thing, the person's version stays until they choose.
class LiveSync : public QObject
{
	Q_OBJECT
public:
	//! NULL without a window: rendering has nothing to keep in step
	static LiveSync * instance();
	static void start();

	bool isModular() const { return m_modular; }
	//! How the song will be stored the next time it is saved
	void setModular( bool modular ) { m_modular = modular; }

	bool save( const QString & projectFile );
	//! Whether the open song has everything the files say
	bool isUpToDate() const { return !m_busy && signature() == m_seen && rebuiltInstruments().isEmpty(); }

private slots:
	void songLoaded();
	void look();

private:
	LiveSync();

	QString signature() const;
	void noteInstruments( const ModularProject::Parts & parts );
	QStringList rebuiltInstruments() const;
	void reload( const QStringList & uris );
	void reload( Track * track, const QStringList & uris );
	void watch( const QString & projectFile );
	QStringList pull();
	void apply( const ModularProject::Parts & now, const ModularProject::Parts & wanted );
	void applyTracks( const QList<Track *> & tracks, const QStringList & files, const QList<QDomElement> & now,
				const QStringList & wantedFiles, const QList<QDomElement> & wanted, bool inBeats );
	void applyTrack( Track * track, const QDomElement & now, const QDomElement & wanted );
	void applyBlocks( Track * track, const QDomElement & now, const QDomElement & wanted );
	void ask( const ModularProject::Sides & sides, const QStringList & conflicts );
	void keepAside( const ModularProject::Parts & parts, const QStringList & files );
	void answer();
	void tell( const QString & title, const QStringList & lines, bool problem );

	ModularProject::Parts current();
	ModularProject::Names names() const;

	bool m_modular;
	bool m_busy;
	QString m_dir;
	QString m_seen;			//!< the files as they were last read
	QString m_moving;		//!< a change seen once; read when it stops
	QStringList m_lastErrors;
	QStringList m_lastConflicts;
	ModularProject::Parts m_baseMine;
	ModularProject::Parts m_baseTheirs;
	QMap<QString, QString> m_manifests;	//!< LV2 instruments of the song and their files
	QMap<QString, QString> m_built;		//!< as they were when they were loaded
	QString m_installed;		//!< every LV2 plugin Carla has heard of
	QTimer m_timer;
} ;


#endif
