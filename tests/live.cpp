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
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <unistd.h>

#include "BBTrackContainer.h"
#include "ConfigManager.h"
#include "EffectChain.h"
#include "Engine.h"
#include "FxMixer.h"
#include "GuiApplication.h"
#include "Instrument.h"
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
	static QElapsedTimer clock;
	printf( "%s %s  (%.1f s)\n", ok ? "ok  " : "FAIL", what, clock.isValid() ? clock.elapsed() / 1000.0 : 0.0 );
	clock.start();
	fflush( stdout );
	s_failed += !ok;
}

void wait( int ms )
{
	QEventLoop loop;
	QTimer::singleShot( ms, &loop, SLOT( quit() ) );
	loop.exec();
}

// until LMMS has taken what is in the files
void settle()
{
	for( int i = 0; i < 400 && !LiveSync::instance()->isUpToDate(); ++i ) { wait( 50 ); }
	wait( 50 );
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

// writes an instrument in Faust and compiles it while LMMS keeps running
bool compile( const QString & folder, const QString & level, const QString & air )
{
	QFile file( folder + "/Pluck.dsp" );
	file.open( QIODevice::WriteOnly );
	file.write( QString( "import(\"stdfaust.lib\");\n"
		"freq = hslider(\"freq\", 440, 20, 20000, 0.01);\n"
		"%2process = os.sawtooth(freq) * button(\"gate\") * hslider(\"gain\", 0.5, 0, 1, 0.01) * %1\n"
		"  : fi.lowpass(2, hslider(\"Brightness\", 2000, 200, 8000, 1)) %3 <: _, _;\n" )
		.arg( level, air.isEmpty() ? "" : "air = hslider(\"" + air + "\", 0.25, 0, 1, 0.01);\n", air.isEmpty() ? "" : "* (1 + air)" ).toUtf8() );
	file.close();
	QProcess process;
	QEventLoop loop;
	QObject::connect( &process, SIGNAL( finished( int, QProcess::ExitStatus ) ), &loop, SLOT( quit() ) );
	process.start( QCoreApplication::applicationDirPath() + "/lmms", QStringList() << "instrument" << file.fileName() );
	loop.exec();
	return process.exitCode() == 0;
}

QString instrumentOf( const QString & file )
{
	InstrumentTrack * track = dynamic_cast<InstrumentTrack *>( trackOf( file ) );
	return track && track->instrument() ? track->instrument()->nodeName() : QString();
}

float loudest( int channel, int ms )
{
	float out = 0;
	for( int i = 0; i < ms / 20; ++i )
	{
		wait( 20 );
		out = qMax( out, Engine::fxMixer()->effectChannel( channel )->m_peakLeft );
	}
	return out;
}

void addTrack( const QString & name, const QJsonObject & track )
{
	put( name, track );
	QJsonObject head = json( "song.json" );
	const QString list = name.section( '/', 0, 0 );
	head[list] = head[list].toArray() << QJsonValue( name );
	put( "song.json", head );
}

QJsonArray without( const QJsonArray & list, const QString & item )
{
	QJsonArray out;
	for( const QJsonValue & one : list ) { if( one.toString() != item ) { out << one; } }
	return out;
}

// instruments, effects, drums and channels that the agent creates in the files
void instruments( const QString & folder )
{
	Song * song = Engine::getSong();
	const QString lead = "tracks/lead.json", synth = "tracks/synth.json", drum = "drums/tick.json";
	const int channel = Engine::fxMixer()->numChannels();
	check( compile( folder, "0.1", "" ), "an instrument is compiled and installed" );

	QJsonObject mixer = json( "mixer.json" );
	mixer["channels"] = mixer["channels"].toArray() << QJsonObject{ { "number", channel }, { "name", "Lead" },
		{ "effects", QJsonArray() << QJsonObject{ { "name", "amplifier" }, { "knobs", QJsonObject{ { "volume", 100 } } } } } };
	put( "mixer.json", mixer );
	QJsonArray notes;
	for( int i = 0; i < 512; ++i ) { notes << QJsonArray{ i * 2, "C4", 2, 100 }; }
	addTrack( lead, { { "name", "Lead" }, { "type", "instrument" }, { "instrument", "carlarack" }, { "plugin", "Pluck" }, { "channel", channel },
		{ "knobs", QJsonObject{ { "Brightness", 3000 } } },
		{ "blocks", QJsonArray() << QJsonObject{ { "bar", 1 }, { "notes", notes } } } } );
	settle();
	check( Engine::fxMixer()->numChannels() == channel + 1 && Engine::fxMixer()->effectChannel( channel )->m_name == "Lead", "a new mixer channel appears" );
	check( instrumentOf( lead ) == "carlarack", "a track with an instrument nobody used appears" );
	song->guiSaveProject();
	check( json( lead )["knobs"].toObject()["Brightness"].toDouble() == 3000, "it has the knobs of the file" );
	check( json( "mixer.json" )["channels"].toArray()[channel].toObject()["effects"].toArray()[0].toObject()["knobs"].toObject().size() > 1, "the new effect of the channel is complete" );

	song->playSong();
	const float quiet = loudest( channel, 800 );
	check( quiet > 0.005, "the new instrument sounds" );
	check( compile( folder, "0.3", "Air" ), "it is compiled again while it plays" );
	settle();
	const float loud = loudest( channel, 800 );
	printf( "     level before %.3f, after %.3f\n", quiet, loud );
	check( song->isPlaying() && loud > 3 * quiet && loud < 5 * quiet, "the open song plays the new version" );
	song->stop();
	song->guiSaveProject();
	QJsonObject knobs = json( lead )["knobs"].toObject();
	check( knobs["Brightness"].toDouble() == 3000 && knobs["Air"].toDouble() == 0.25, "its knobs keep their values and the new one appears" );
	QJsonObject track = json( lead );
	knobs["Air"] = 0.5;
	track["knobs"] = knobs;
	put( lead, track );
	settle();
	song->guiSaveProject();
	check( json( lead )["knobs"].toObject()["Air"].toDouble() == 0.5 && !question(), "the new knob can be set" );

	addTrack( synth, { { "name", "Synth" }, { "type", "instrument" }, { "instrument", "kicker" }, { "knobs", QJsonObject{ { "decay", 300 } } }, { "blocks", QJsonArray() } } );
	settle();
	song->guiSaveProject();
	track = json( synth );
	check( instrumentOf( synth ) == "kicker" && track["knobs"].toObject()["decay"].toDouble() == 300 && track["knobs"].toObject().size() > 5, "a track with an instrument of LMMS appears" );
	track["instrument"] = "tripleoscillator";
	track["knobs"] = QJsonObject();
	track["effects"] = QJsonArray() << QJsonObject{ { "name", "reverbsc" } } << QJsonObject{ { "name", "amplifier" } };
	put( synth, track );
	settle();
	InstrumentTrack * played = dynamic_cast<InstrumentTrack *>( trackOf( synth ) );
	check( instrumentOf( synth ) == "tripleoscillator" && played->name() == "Synth", "the instrument of a track is replaced" );
	song->guiSaveProject();
	track = json( synth );
	check( track["effects"].toArray().size() == 2 && !track["effects"].toArray()[0].toObject()["knobs"].toObject().isEmpty(), "effects are added" );
	track["effects"] = QJsonArray() << track["effects"].toArray()[1];
	put( synth, track );
	settle();
	song->guiSaveProject();
	track = json( synth );
	check( track["effects"].toArray().size() == 1 && track["effects"].toArray()[0].toObject()["name"].toString() == "amplifier", "an effect is removed" );

	const int drums = Engine::getBBTrackContainer()->tracks().size();
	QJsonObject beats = json( "beats.json" );
	const QJsonArray original = beats["beats"].toArray();
	QJsonArray changed = original;
	QJsonObject beat = changed[0].toObject(), rows = beat["steps"].toObject();
	rows["tick"] = QJsonObject{ { "steps", "...." }, { "notes", QJsonArray() << QJsonArray{ 0, "C4", "step", 90 } } };
	beat["steps"] = rows;
	changed[0] = beat;
	beats["beats"] = changed;
	put( "beats.json", beats );
	addTrack( drum, { { "name", "Tick" }, { "type", "instrument" }, { "instrument", "kicker" } } );
	settle();
	check( Engine::getBBTrackContainer()->tracks().size() == drums + 1, "a new drum appears" );
	song->guiSaveProject();
	check( json( "beats.json" )["beats"].toArray()[0].toObject()["steps"].toObject().contains( "tick" ), "it plays in its beat" );
	QJsonObject head = json( "song.json" );
	head["drums"] = without( head["drums"].toArray(), drum );
	put( "beats.json", [&]() { QJsonObject b = json( "beats.json" ); QJsonArray all = b["beats"].toArray();
		for( int i = 0; i < all.size(); ++i ) { QJsonObject o = all[i].toObject(), st = o["steps"].toObject(); st.remove( "tick" ); o["steps"] = st; all[i] = o; }
		b["beats"] = all; return b; }() );
	QFile::remove( s_parts.filePath( drum ) );
	put( "song.json", head );
	settle();
	check( Engine::getBBTrackContainer()->tracks().size() == drums, "a drum is removed" );
	check( song->guiSaveProject() && !question(), "it saves without clashes" );
}

// LMMS crashes now and then when it closes; nothing is left to check by then
int finish()
{
	printf( "%s\n", s_failed ? "FAILED" : "ALL GOOD" );
	fflush( stdout );
	_exit( s_failed != 0 );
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

	if( qstrcmp( argv[3], "instruments" ) == 0 )
	{
		instruments( QFileInfo( project ).absolutePath() );
		return finish();
	}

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
	settle();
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
	settle();
	check( first->notes()[0]->key() == 38 && block( trackB, 0 )->notes()[0]->getVolume() == 33, "both changes live together" );
	song->guiSaveProject();
	check( json( b )["blocks"].toArray()[0].toObject()["notes"].toArray()[0].toArray()[3].toInt() == 33 &&
		json( a )["blocks"].toArray()[0].toObject()["notes"].toArray()[0].toArray()[1].toString() == "D3", "both reach the files" );
	block( trackB, 0 )->notes()[0]->setVolume( other );

	// 4. both change the same block
	first->notes()[0]->setKey( 40 );
	editNote( a, 0, 0, 1, "F3" );
	settle();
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
	settle();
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
	settle();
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
	settle();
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
	settle();
	song->guiSaveProject();
	check( json( "mixer.json" )["channels"].toArray()[0].toObject()["volume"].toDouble() == 0.5, "the mixer changes" );

	// 8. while it plays
	song->playSong();
	for( int i = 0; i < 6; ++i )
	{
		editNote( a, 0, 0, 3, 50 + i );
		editNote( b, 0, 0, 3, 60 + i );
		settle();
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
		settle();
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
	return finish();
}
