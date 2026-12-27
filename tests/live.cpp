/*
 * live.cpp - the real LMMS, without a screen, while its files change underneath
 *
 * This file is part of LMMS-IA - SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <cstdio>
#include <functional>

#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <unistd.h>

#include "BBTrackContainer.h"
#include "ConfigManager.h"
#include "Engine.h"
#include "GuiApplication.h"
#include "InstrumentTrack.h"
#include "LiveSync.h"
#include "MainApplication.h"
#include "NotePlayHandle.h"
#include "Pattern.h"
#include "ProjectJournal.h"
#include "Song.h"

namespace
{

int s_failed = 0;
QDir s_parts;

void check( bool ok, const char * what )
{
	printf( "%s %s\n", ok ? "ok  " : "FAIL", what );
	fflush( stdout );
	s_failed += !ok;
}

void wait( int ms )
{
	QEventLoop loop;
	QTimer::singleShot( ms, &loop, SLOT( quit() ) );
	loop.exec();
}

QByteArray read( const QString & name )
{
	QFile file( s_parts.filePath( name ) );
	file.open( QIODevice::ReadOnly );
	return file.readAll();
}

void write( const QString & name, const QByteArray & text )
{
	QFile file( s_parts.filePath( name ) );
	file.open( QIODevice::WriteOnly );
	file.write( text );
}

QJsonObject json( const QString & name ) { return QJsonDocument::fromJson( read( name ) ).object(); }
void put( const QString & name, const QJsonObject & o ) { write( name, QJsonDocument( o ).toJson() ); }

// changes one field of one note: note [block][index][field] = value
void editNote( const QString & name, int block, int index, int field, const QJsonValue & value )
{
	QJsonObject track = json( name );
	QJsonArray blocks = track["blocks"].toArray();
	QJsonObject one = blocks[block].toObject();
	QJsonArray notes = one["notes"].toArray(), note = notes[index].toArray();
	note[field] = value;
	notes[index] = note;
	one["notes"] = notes;
	blocks[block] = one;
	track["blocks"] = blocks;
	put( name, track );
}

Track * trackOf( const QString & file )
{
	for( Track * track : Engine::getSong()->tracks() ) { if( track->property( "modularFile" ).toString() == file ) { return track; } }
	return NULL;
}

Pattern * block( Track * track, int index ) { return dynamic_cast<Pattern *>( track->getTCOs()[index] ); }

// tracks whose first block has notes and whose instrument has a numeric first knob
QStringList melodies()
{
	QStringList found;
	for( const QJsonValue & file : json( "song.json" )["tracks"].toArray() )
	{
		const QJsonObject track = json( file.toString() ), knobs = track["knobs"].toObject();
		const QJsonArray blocks = track["blocks"].toArray();
		if( !knobs.isEmpty() && knobs.begin().value().isDouble() && !blocks.isEmpty() &&
			!blocks[0].toObject()["notes"].toArray().isEmpty() ) { found << file.toString(); }
	}
	return found;
}

int conflictsKept() { return QDir( s_parts.filePath( "conflicts" ) ).entryList( QDir::Dirs | QDir::NoDotAndDotDot ).size(); }

QMessageBox * question()
{
	for( QWidget * w : QApplication::topLevelWidgets() ) { if( QMessageBox * box = qobject_cast<QMessageBox *>( w ) ) { if( box->isVisible() ) { return box; } } }
	return NULL;
}

}	// namespace


int main( int argc, char ** argv )
{
	NotePlayHandleManager::init();
	MainApplication app( argc, argv );
	ConfigManager::inst()->loadConfigFile( QString::fromLocal8Bit( argv[2] ) );
	new GuiApplication();
	LiveSync::start();
	Song * song = Engine::getSong();
	const QString project = QString::fromLocal8Bit( argv[1] );

	// a new song
	song->createNewProject();
	check( LiveSync::instance()->isModular(), "a new song is modular" );
	const QString created = QFileInfo( project ).absoluteDir().filePath( "new.mmp" );
	check( song->guiSaveProjectAs( created ) && QFile::exists( created.left( created.size() - 4 ) + ".parts/song.json" ), "a new song is stored in parts" );

	song->loadProject( project );
	wait( 300 );
	s_parts = QDir( project.left( project.size() - 4 ) + ".parts" );
	check( LiveSync::instance()->isModular() && !song->tracks().isEmpty(), "a modular project opens" );

	const QStringList files = melodies();
	if( files.size() < 2 || json( "beats.json" )["beats"].toArray().isEmpty() )
	{
		printf( "This test needs a song with two melodies and a beat\n" );
		fflush( stdout );
		_exit( 2 );
	}
	const QString a = files[0], b = files[1];
	Track * trackA = trackOf( a );
	Track * trackB = trackOf( b );
	Pattern * first = block( trackA, 0 );
	const int key = first->notes()[0]->key(), other = block( trackB, 0 )->notes()[0]->getVolume();

	// saving without changes
	check( song->guiSaveProject(), "it saves" );
	const QByteArray saved = read( a );

	// 1. the agent changes a note, a knob, the tempo and a hit
	editNote( a, 0, 0, 1, "C3" );
	QJsonObject track = json( a );
	QJsonObject knobs = track["knobs"].toObject();
	const QString knob = knobs.keys().first();
	const double before = knobs[knob].toDouble();
	knobs[knob] = before * 0.5 + 0.25;
	track["knobs"] = knobs;
	track["volume"] = 61;
	put( a, track );
	QJsonObject head = json( "song.json" );
	head["tempo"] = 131;
	put( "song.json", head );
	wait( 1200 );
	check( block( trackA, 0 ) == first && first->notes()[0]->key() == 36, "a note changes in the open block" );
	check( song->getTempo() == 131, "the tempo changes" );
	check( static_cast<InstrumentTrack *>( trackA )->volumeModel()->value() == 61, "the volume changes" );
	song->guiSaveProject();
	check( qAbs( json( a )["knobs"].toObject()[knob].toDouble() - ( before * 0.5 + 0.25 ) ) < 1e-3, "a knob changes inside the plugin" );

	// 2. undo: the last steps are the agent's
	int steps = 0;
	for( ; steps < 60 && first->notes()[0]->key() == 36; ++steps ) { Engine::projectJournal()->undo(); }
	printf( "     undo steps: %d\n", steps );
	check( steps <= 6, "each change of the agent is one step back" );
	check( first->notes()[0]->key() == key, "Ctrl+Z takes the agent's note back" );
	song->guiSaveProject();

	// 3. the person changes one track and the agent another
	block( trackB, 0 )->notes()[0]->setVolume( 33 );
	editNote( a, 0, 0, 1, "D3" );
	wait( 1200 );
	check( first->notes()[0]->key() == 38 && block( trackB, 0 )->notes()[0]->getVolume() == 33, "both changes live together" );
	song->guiSaveProject();
	check( json( b )["blocks"].toArray()[0].toObject()["notes"].toArray()[0].toArray()[3].toInt() == 33 &&
		json( a )["blocks"].toArray()[0].toObject()["notes"].toArray()[0].toArray()[1].toString() == "D3", "both reach the files" );
	block( trackB, 0 )->notes()[0]->setVolume( other );

	// 4. both change the same block
	first->notes()[0]->setKey( 40 );
	editNote( a, 0, 0, 1, "F3" );
	wait( 1200 );
	QMessageBox * box = question();
	check( first->notes()[0]->key() == 40 && conflictsKept() == 1 && box, "on a clash the person's note stays and LMMS asks" );
	if( box )
	{
		for( QAbstractButton * button : box->buttons() ) { if( box->buttonRole( button ) == QMessageBox::AcceptRole ) { button->click(); break; } }
	}
	wait( 300 );
	check( first->notes()[0]->key() == 41, "\"Use the agent's\" applies its version" );
	song->guiSaveProject();

	// 5. a broken file changes nothing and never blocks saving
	const QByteArray good = read( a );
	write( a, good.left( good.size() / 2 ) );
	wait( 1200 );
	check( first->notes()[0]->key() == 41, "a broken file changes nothing" );
	first->notes()[0]->setKey( 42 );
	song->guiSaveProject();
	check( !json( a ).isEmpty() && conflictsKept() == 2, "saving still works and keeps the broken file aside" );

	// 6. a new track, a renamed one, a removed one and a new beat
	const int count = song->tracks().size(), beatCount = Engine::getBBTrackContainer()->numOfBBs();
	QJsonObject fresh = json( a );
	fresh["name"] = "Fresh";
	put( "tracks/fresh.json", fresh );
	head = json( "song.json" );
	QJsonArray list = head["tracks"].toArray();
	list.append( QString( "tracks/fresh.json" ) );
	head["tracks"] = list;
	put( "song.json", head );
	QJsonObject beats = json( "beats.json" );
	QJsonArray all = beats["beats"].toArray();
	QJsonObject beat = all[0].toObject();
	beat["name"] = "New beat";
	beat["bars"] = QJsonArray() << 2;
	all.append( beat );
	beats["beats"] = all;
	put( "beats.json", beats );
	trackA->setName( "Renamed" );
	wait( 1500 );
	check( song->tracks().size() == count + 2 && trackOf( "tracks/fresh.json" ) != NULL, "a new track and a new beat appear" );
	check( Engine::getBBTrackContainer()->numOfBBs() == beatCount + 1, "the drums have the new beat" );
	song->guiSaveProject();
	check( json( a )["name"].toString() == "Renamed", "a renamed track keeps its file" );
	head = json( "song.json" );
	list = head["tracks"].toArray();
	for( int i = 0; i < list.size(); ++i ) { if( list[i].toString() == "tracks/fresh.json" ) { list.removeAt( i ); break; } }
	head["tracks"] = list;
	QFile::remove( s_parts.filePath( "tracks/fresh.json" ) );
	put( "song.json", head );
	wait( 1200 );
	check( trackOf( "tracks/fresh.json" ) == NULL && song->tracks().size() == count + 1, "a removed track disappears" );
	song->guiSaveProject();

	// 7. the mixer
	QJsonObject mixer = json( "mixer.json" );
	QJsonArray channels = mixer["channels"].toArray();
	QJsonObject master = channels[0].toObject();
	master["volume"] = 0.5;
	channels[0] = master;
	mixer["channels"] = channels;
	put( "mixer.json", mixer );
	wait( 1200 );
	song->guiSaveProject();
	check( json( "mixer.json" )["channels"].toArray()[0].toObject()["volume"].toDouble() == 0.5, "the mixer changes" );

	// 8. while it plays
	song->playSong();
	for( int i = 0; i < 6; ++i )
	{
		editNote( a, 0, 0, 3, 50 + i );
		editNote( b, 0, 0, 3, 60 + i );
		wait( 750 );
	}
	for( int i = 0; i < 4; ++i )
	{
		Engine::projectJournal()->undo();
		wait( 40 );
	}
	for( int i = 0; i < 4; ++i )
	{
		Engine::projectJournal()->redo();
		wait( 40 );
	}
	check( song->isPlaying() && first->notes()[0]->getVolume() == 55, "changes arrive while the song plays" );
	song->stop();

	// 9. an effect of a track, there and back
	QString wet;
	for( const QJsonValue & file : json( "song.json" )["tracks"].toArray() )
	{
		if( wet.isEmpty() && !json( file.toString() )["effects"].toArray().isEmpty() ) { wet = file.toString(); }
	}
	if( !wet.isEmpty() )
	{
		const auto isOn = [&]() { return json( wet )["effects"].toArray()[0].toObject()["on"].toBool( true ); };
		song->guiSaveProject();
		const bool on = isOn();
		QJsonObject owner = json( wet );
		QJsonArray effects = owner["effects"].toArray();
		QJsonObject effect = effects[0].toObject();
		effect["on"] = !on;
		effects[0] = effect;
		owner["effects"] = effects;
		put( wet, owner );
		wait( 1200 );
		song->guiSaveProject();
		check( isOn() == !on, "an effect changes" );
		Engine::projectJournal()->undo();
		song->guiSaveProject();
		check( isOn() == on, "one Ctrl+Z takes the effect back" );
	}

	QElapsedTimer clock;
	clock.start();
	song->guiSaveProject();
	printf( "     saving takes %lld ms\n", clock.elapsed() );

	// 10. as a single file for any LMMS
	LiveSync::instance()->setModular( false );
	const QString single = project.left( project.size() - 4 ) + "-single.mmp";
	song->guiSaveProjectAs( single );
	QFile whole( single );
	whole.open( QIODevice::ReadOnly );
	check( whole.readAll().contains( "<instrumenttrack" ), "it can be stored in a single file" );
	Q_UNUSED( saved );
	printf( "%s\n", s_failed ? "FAILED" : "ALL GOOD" );
	fflush( stdout );
	_exit( s_failed != 0 );
}
