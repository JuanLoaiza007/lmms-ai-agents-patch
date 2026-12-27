/*
 * LiveSync.cpp - keeps the open song and the files of a modular project in step
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "LiveSync.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>

#include "AutomationPattern.h"
#include "BBEditor.h"
#include "BBTrackContainer.h"
#include "DataFile.h"
#include "EffectChain.h"
#include "embed.h"
#include "Engine.h"
#include "FxMixer.h"
#include "FxMixerView.h"
#include "GuiApplication.h"
#include "Instrument.h"
#include "InstrumentTrack.h"
#include "MainWindow.h"
#include "Mixer.h"
#include "PluginCatalog.h"
#include "ProjectJournal.h"
#include "Song.h"
#include "SongEditor.h"
#include "TextFloat.h"
#include "Track.h"
#include "TrackContainerView.h"


namespace
{

LiveSync * s_instance = NULL;

const char * const FileProperty = "modularFile";
const int LookEvery = 300;	// ms
const int MaxLines = 6;

QList<QDomElement> childrenOf( const QDomElement & parent, const QString & tag )
{
	QList<QDomElement> found;
	for( QDomElement e = parent.firstChildElement( tag ); !e.isNull(); e = e.nextSiblingElement( tag ) ) { found << e; }
	return found;
}

QString modelValue( const QDomElement & e, const QString & name )
{
	const QDomElement child = e.firstChildElement( name );
	return child.hasAttribute( "value" ) ? child.attribute( "value" ) : e.attribute( name );
}

void setModel( AutomatableModel * model, const QDomElement & now, const QDomElement & wanted, const QString & name )
{
	if( modelValue( now, name ).toFloat() != modelValue( wanted, name ).toFloat() )
	{
		model->setValue( modelValue( wanted, name ).toFloat() );
	}
}

QDomElement rackOf( const QDomElement & container )
{
	for( const QDomElement & track : childrenOf( container, "track" ) )
	{
		const QDomElement rack = track.firstChildElement( "bbtrack" ).firstChildElement( "trackcontainer" );
		if( !rack.isNull() ) { return rack; }
	}
	return QDomElement();
}

QList<Track *> songTracks( bool beats )
{
	QList<Track *> found;
	for( Track * track : Engine::getSong()->tracks() )
	{
		if( ( track->type() == Track::BBTrack ) == beats ) { found << track; }
	}
	return found;
}

void removeTrack( Track * track )
{
	TrackContainerView * const editors[] = { gui->songEditor()->m_editor, gui->getBBEditor()->trackContainerView() };
	for( TrackContainerView * editor : editors )
	{
		for( TrackView * view : editor->trackViews() )
		{
			if( view->getTrack() == track )
			{
				editor->deleteTrackView( view );
				return;
			}
		}
	}
}

// restoring something big is one step back, not one for each of its knobs
struct OneStep
{
	OneStep() : was( Engine::projectJournal()->isJournalling() ) { Engine::projectJournal()->setJournalling( false ); }
	~OneStep() { Engine::projectJournal()->setJournalling( was ); }
	const bool was;
};

// Carla lists the LV2 plugins only once; the next rack loads a new copy of it
void renewCarla()
{
	qApp->setProperty( "carlaGeneration", qApp->property( "carlaGeneration" ).toInt() + 1 );
}

}	// namespace


LiveSync * LiveSync::instance()
{
	return s_instance;
}


void LiveSync::start()
{
	if( s_instance == NULL ) { s_instance = new LiveSync; }
}


LiveSync::LiveSync() :
	QObject( Engine::getSong() ),
	m_modular( true ),
	m_busy( false ),
	m_installed( PluginCatalog::lv2Signature() )
{
	connect( Engine::getSong(), SIGNAL( projectLoaded() ), this, SLOT( songLoaded() ) );
	connect( &m_timer, SIGNAL( timeout() ), this, SLOT( look() ) );
}


// the file of each track, kept with it so that renaming a track does not move its file
ModularProject::Names LiveSync::names() const
{
	ModularProject::Names out;
	for( Track * track : songTracks( false ) ) { out.tracks << track->property( FileProperty ).toString(); }
	for( Track * track : Engine::getBBTrackContainer()->tracks() ) { out.drums << track->property( FileProperty ).toString(); }
	return out;
}


ModularProject::Parts LiveSync::current()
{
	DataFile whole( DataFile::SongProject );
	Engine::getSong()->saveTo( whole );
	const ModularProject::Parts parts = ModularProject::split( whole, names() );
	noteInstruments( parts );
	if( !parts.contains( "error" ) )
	{
		const ModularProject::Names given = ModularProject::names( parts );
		const QList<Track *> melodic = songTracks( false );
		const TrackContainer::TrackList drums = Engine::getBBTrackContainer()->tracks();
		for( int i = 0; i < melodic.size(); ++i ) { melodic[i]->setProperty( FileProperty, given.tracks.value( i ) ); }
		for( int i = 0; i < drums.size(); ++i ) { drums[i]->setProperty( FileProperty, given.drums.value( i ) ); }
	}
	return parts;
}


void LiveSync::watch( const QString & projectFile )
{
	m_dir = QFileInfo( projectFile ).absoluteDir().filePath( ModularProject::defaultPartsDir( projectFile ) );
	m_seen = signature();
	m_moving.clear();
	m_timer.start( LookEvery );
}


void LiveSync::songLoaded()
{
	const QString projectFile = Engine::getSong()->projectFileName();
	m_timer.stop();
	m_lastErrors.clear();
	m_lastConflicts.clear();
	QFile file( projectFile );
	QDomDocument index;
	const bool readable = file.open( QIODevice::ReadOnly );
	m_modular = readable && index.setContent( file.readAll() ) && ModularProject::isIndex( index );
	if( !m_modular )
	{
		// a new song comes from a template and has no file yet
		m_modular = projectFile.endsWith( ".mpt" );
		return;
	}

	watch( projectFile );
	m_dir = ModularProject::partsDir( projectFile, index );
	m_seen = signature();
	m_baseTheirs = ModularProject::readParts( m_dir );
	const ModularProject::Names given = ModularProject::names( m_baseTheirs );
	const QList<Track *> melodic = songTracks( false );
	const TrackContainer::TrackList drums = Engine::getBBTrackContainer()->tracks();
	for( int i = 0; i < melodic.size(); ++i ) { melodic[i]->setProperty( FileProperty, given.tracks.value( i ) ); }
	for( int i = 0; i < drums.size(); ++i ) { drums[i]->setProperty( FileProperty, given.drums.value( i ) ); }
	m_baseMine = current();
}


QString LiveSync::signature() const
{
	QStringList out;
	QDirIterator it( m_dir, { "*.json", "*.xml" }, QDir::Files, QDirIterator::Subdirectories );
	while( it.hasNext() )
	{
		it.next();
		if( it.filePath().contains( "/conflicts/" ) ) { continue; }
		out << it.filePath() + QString( "|%1|%2" ).arg( it.fileInfo().size() ).arg( it.fileInfo().lastModified().toMSecsSinceEpoch() );
	}
	out.sort();
	return out.join( '\n' );
}


void LiveSync::look()
{
	Song * song = Engine::getSong();
	if( m_busy || !m_modular || song->isLoadingProject() || song->isExporting() || QApplication::mouseButtons() )
	{
		return;
	}
	const QString now = signature();
	if( now != m_seen )
	{
		// an agent writes several files: wait until they stop changing
		if( now != m_moving ) { m_moving = now; return; }
		pull();
	}
	const QStringList rebuilt = rebuiltInstruments();
	if( !rebuilt.isEmpty() ) { reload( rebuilt ); }
	if( QFileInfo::exists( QDir( m_dir ).filePath( ".sync/request" ) ) ) { answer(); }
}


void LiveSync::noteInstruments( const ModularProject::Parts & parts )
{
	static const QRegularExpression uri( "<URI>([^<]+)</URI>" );
	for( auto it = parts.begin(); it != parts.end(); ++it )
	{
		if( !it.key().startsWith( "internal/" ) ) { continue; }
		const QString found = uri.match( QString::fromUtf8( it.value() ) ).captured( 1 );
		if( found.isEmpty() || m_manifests.contains( found ) ) { continue; }
		m_manifests[found] = PluginCatalog::lv2( found ).manifest;
		m_built[found] = PluginCatalog::fileSignature( m_manifests[found] );
	}
}


QStringList LiveSync::rebuiltInstruments() const
{
	QStringList out;
	for( const QString & uri : m_manifests.keys() )
	{
		const QString now = PluginCatalog::fileSignature( m_manifests[uri] );
		if( !now.isEmpty() && now != m_built[uri] ) { out << uri; }
	}
	return out;
}


// an instrument was compiled again: every track that plays it loads the new one
void LiveSync::reload( const QStringList & uris )
{
	m_busy = true;
	const ModularProject::Parts before = current();
	for( const QString & uri : uris ) { m_built[uri] = PluginCatalog::fileSignature( m_manifests[uri] ); }
	m_installed = PluginCatalog::lv2Signature();
	renewCarla();
	{
		OneStep quiet;
		for( Track * track : songTracks( false ) + Engine::getBBTrackContainer()->tracks().toList() ) { reload( track, uris ); }
	}
	const ModularProject::Parts after = current();
	if( !before.contains( "error" ) && !after.contains( "error" ) )
	{
		// new knobs are not something the person changed
		QStringList ignored;
		m_baseMine = ModularProject::merge( { m_baseMine, m_baseMine, before, after }, ignored );
	}
	m_busy = false;
	QStringList names;
	for( const QString & uri : uris ) { names << uri.section( '/', -1 ); }
	tell( tr( "Instrument updated" ), names, false );
}


void LiveSync::reload( Track * track, const QStringList & uris )
{
	InstrumentTrack * played = dynamic_cast<InstrumentTrack *>( track );
	if( played == NULL || played->instrument() == NULL || played->instrument()->nodeName() != "carlarack" ) { return; }
	QDomDocument doc;
	QDomElement box = doc.createElement( "instrument" );
	doc.appendChild( box );
	const QDomElement state = played->instrument()->saveState( doc, box );
	if( !uris.contains( state.firstChildElement( "CARLA-PROJECT" ).firstChildElement( "Plugin" ).firstChildElement( "Info" ).firstChildElement( "URI" ).text() ) ) { return; }
	PluginCatalog::refit( box );
	const QString name = track->name();
	Engine::mixer()->requestChangeInModel();
	played->loadInstrument( "carlarack" )->restoreState( state );
	track->setName( name );
	Engine::mixer()->doneChangeInModel();
}


// takes what changed in the files; returns their errors, and then nothing is taken
QStringList LiveSync::pull()
{
	m_seen = signature();
	m_moving.clear();
	const ModularProject::Parts theirs = ModularProject::readParts( m_dir );
	if( theirs == m_baseTheirs )
	{
		m_lastErrors.clear();
		return QStringList();
	}
	QStringList errors;
	ModularProject::join( theirs, errors );
	const ModularProject::Parts mine = errors.isEmpty() ? current() : ModularProject::Parts();
	if( mine.contains( "error" ) ) { errors << QString::fromUtf8( mine["error"] ); }
	if( !errors.isEmpty() )
	{
		if( errors != m_lastErrors ) { tell( tr( "The files have errors; nothing was changed" ), errors, true ); }
		m_lastErrors = errors;
		return errors;
	}
	m_lastErrors.clear();

	const ModularProject::Sides sides = { m_baseMine, mine, m_baseTheirs, theirs };
	QStringList conflicts, ignored;
	const ModularProject::Parts merged = ModularProject::merge( sides, conflicts );
	ModularProject::join( merged, errors );
	if( !errors.isEmpty() )
	{
		tell( tr( "Your changes and the files do not fit together; nothing was changed" ), errors, true );
		m_lastErrors = errors;
		return errors;
	}
	apply( mine, merged );

	// what the person has not saved yet must still count as their change
	m_baseMine = ModularProject::merge( { m_baseMine, m_baseMine, m_baseTheirs, theirs }, ignored );
	m_baseTheirs = theirs;
	Engine::getSong()->setModified();
	m_lastConflicts = conflicts;
	if( !conflicts.isEmpty() )
	{
		QStringList files;
		for( const QString & conflict : conflicts ) { files << conflict.section( " > ", 0, 0 ); }
		keepAside( theirs, files );
		ask( sides, conflicts );
	}
	else
	{
		tell( tr( "Project updated from its files" ), QStringList(), false );
	}
	return QStringList();
}


void LiveSync::apply( const ModularProject::Parts & now, const ModularProject::Parts & wanted )
{
	m_busy = true;
	QStringList errors;
	const QDomDocument a = ModularProject::join( now, errors ), b = ModularProject::join( wanted, errors );
	ModularProject::refit( b );
	const QString installed = PluginCatalog::lv2Signature();
	if( installed != m_installed )
	{
		m_installed = installed;
		renewCarla();
	}
	const QDomElement songA = a.documentElement().firstChildElement( "song" ), songB = b.documentElement().firstChildElement( "song" );
	const QDomElement headA = a.documentElement().firstChildElement( "head" ), headB = b.documentElement().firstChildElement( "head" );
	const QDomElement boxA = songA.firstChildElement( "trackcontainer" ), boxB = songB.firstChildElement( "trackcontainer" );
	Song * song = Engine::getSong();

	Engine::mixer()->requestChangeInModel();
	setModel( &song->m_tempoModel, headA, headB, "bpm" );
	setModel( &song->m_masterVolumeModel, headA, headB, "mastervol" );
	setModel( &song->m_masterPitchModel, headA, headB, "masterpitch" );

	bool redrawMixer = false;	// it closes the windows of its effects
	const QList<QDomElement> channelsA = childrenOf( songA.firstChildElement( "fxmixer" ), "fxchannel" );
	const QList<QDomElement> channelsB = childrenOf( songB.firstChildElement( "fxmixer" ), "fxchannel" );
	for( int i = 0; i < channelsB.size(); ++i )
	{
		if( i >= channelsA.size() ) { gui->fxMixerView()->addNewChannel(); }
		else if( ModularProject::difference( channelsA[i], channelsB[i] ).isEmpty() ) { continue; }
		FxChannel * channel = Engine::fxMixer()->effectChannel( channelsB[i].attribute( "num" ).toInt() );
		const QDomElement was = channelsA.value( i );
		if( was.isNull() )
		{
			channel->m_volumeModel.setValue( modelValue( channelsB[i], "volume" ).toFloat() );
			channel->m_muteModel.setValue( modelValue( channelsB[i], "muted" ).toFloat() );
		}
		else
		{
			setModel( &channel->m_volumeModel, was, channelsB[i], "volume" );
			setModel( &channel->m_muteModel, was, channelsB[i], "muted" );
		}
		redrawMixer = redrawMixer || channel->m_name != channelsB[i].attribute( "name" );
		channel->m_name = channelsB[i].attribute( "name" );
		const QDomElement chain = channelsB[i].firstChildElement( "fxchain" );
		if( !ModularProject::difference( was.firstChildElement( "fxchain" ), chain ).isEmpty() )
		{
			OneStep quiet;
			channel->m_fxChain.restoreState( chain );
			redrawMixer = true;
		}
	}

	// beats first: a new one gives every drum a pattern to fill
	QList<QDomElement> tracks[2], beats[2];
	const QDomElement boxes[2] = { boxA, boxB };
	for( int side = 0; side < 2; ++side )
	{
		for( const QDomElement & e : childrenOf( boxes[side], "track" ) ) { ( e.attribute( "type" ) == "1" ? beats : tracks )[side] << e; }
	}
	const QList<Track *> liveBeats = songTracks( true );
	for( int i = 0; i < beats[1].size(); ++i )
	{
		if( i < liveBeats.size() && i < beats[0].size() ) { applyTrack( liveBeats[i], beats[0][i], beats[1][i] ); }
		else
		{
			OneStep quiet;
			Track::create( beats[1][i], song );
		}
	}
	const ModularProject::Names namesA = ModularProject::names( now ), namesB = ModularProject::names( wanted );
	applyTracks( Engine::getBBTrackContainer()->tracks().toList(), namesA.drums, childrenOf( rackOf( boxA ), "track" ), namesB.drums, childrenOf( rackOf( boxB ), "track" ), true );
	applyTracks( songTracks( false ), namesA.tracks, tracks[0], namesB.tracks, tracks[1], false );

	AutomationPattern::resolveAllIDs();
	Engine::mixer()->doneChangeInModel();
	if( redrawMixer )
	{
		OneStep quiet;
		gui->fxMixerView()->refreshDisplay();
	}
	song->updateLength();
	m_busy = false;
}


void LiveSync::applyTracks( const QList<Track *> & tracks, const QStringList & files, const QList<QDomElement> & now,
				const QStringList & wantedFiles, const QList<QDomElement> & wanted, bool inBeats )
{
	for( int i = 0; i < qMin( tracks.size(), now.size() ); ++i )
	{
		const int target = wantedFiles.indexOf( files.value( i ) );
		if( target >= 0 && target < wanted.size() ) { applyTrack( tracks[i], now[i], wanted[target] ); }
		else { removeTrack( tracks[i] ); }
	}
	for( int i = 0; i < wanted.size(); ++i )
	{
		if( files.contains( wantedFiles.value( i ) ) ) { continue; }
		OneStep quiet;
		Track * track = Track::create( wanted[i], inBeats ? static_cast<TrackContainer *>( Engine::getBBTrackContainer() ) : Engine::getSong() );
		if( track ) { track->setProperty( FileProperty, wantedFiles.value( i ) ); }
	}
}


void LiveSync::applyTrack( Track * track, const QDomElement & now, const QDomElement & wanted )
{
	if( ModularProject::difference( now, wanted ).isEmpty() ) { return; }
	if( track->name() != wanted.attribute( "name" ) ) { track->setName( wanted.attribute( "name" ) ); }
	setModel( track->getMutedModel(), now, wanted, "muted" );

	const QDomElement a = now.firstChildElement( "instrumenttrack" ), b = wanted.firstChildElement( "instrumenttrack" );
	InstrumentTrack * played = dynamic_cast<InstrumentTrack *>( track );
	if( played && !ModularProject::difference( a, b ).isEmpty() )
	{
		setModel( played->volumeModel(), a, b, "vol" );
		setModel( played->panningModel(), a, b, "pan" );
		setModel( played->effectChannelModel(), a, b, "fxch" );
		const QDomElement instrument = b.firstChildElement( "instrument" );
		if( a.firstChildElement( "instrument" ).attribute( "name" ) != instrument.attribute( "name" ) )
		{
			track->addJournalCheckPoint();
			OneStep quiet;
			const QString name = track->name();
			played->loadInstrument( instrument.attribute( "name" ) )->restoreState( instrument.firstChildElement() );
			track->setName( name );
		}
		else if( played->instrument() && !ModularProject::difference( a.firstChildElement( "instrument" ), instrument ).isEmpty() )
		{
			played->instrument()->addJournalCheckPoint();
			OneStep quiet;
			played->instrument()->restoreState( instrument.firstChildElement() );
		}
		const QDomElement chain = b.firstChildElement( "fxchain" );
		if( !ModularProject::difference( a.firstChildElement( "fxchain" ), chain ).isEmpty() )
		{
			track->addJournalCheckPoint();	// effects keep no history of their own
			OneStep quiet;
			played->audioPort()->effects()->restoreState( chain );
		}
	}
	applyBlocks( track, now, wanted );
}


void LiveSync::applyBlocks( Track * track, const QDomElement & now, const QDomElement & wanted )
{
	const QString tag = track->type() == Track::InstrumentTrack ? "pattern" : track->type() == Track::BBTrack ? "bbtco" :
		track->type() == Track::AutomationTrack ? "automationpattern" : "";
	if( tag.isEmpty() ) { return; }

	QMap<int, QDomElement> a, b;
	const QList<QDomElement> listA = childrenOf( now, tag ), listB = childrenOf( wanted, tag );
	for( const QDomElement & e : listA ) { a[e.attribute( "pos" ).toInt()] = e; }
	for( const QDomElement & e : listB ) { b[e.attribute( "pos" ).toInt()] = e; }
	QMap<int, TrackContentObject *> live;
	for( TrackContentObject * block : track->getTCOs() ) { live[block->startPosition()] = block; }

	const bool stacked = a.size() != listA.size() || b.size() != listB.size() || live.size() != track->getTCOs().size();
	bool sameBlocks = !stacked;
	for( const int pos : b.keys() ) { sameBlocks = sameBlocks && live.contains( pos ); }
	for( const int pos : live.keys() ) { sameBlocks = sameBlocks && b.contains( pos ); }
	if( !sameBlocks ) { track->addJournalCheckPoint(); }	// one step back restores the whole track

	if( stacked )
	{
		while( !track->getTCOs().isEmpty() ) { delete track->getTCOs().first(); }
		for( const QDomElement & e : listB ) { track->createTCO( MidiTime( e.attribute( "pos" ).toInt() ) )->restoreState( e ); }
		return;
	}
	for( const int pos : live.keys() )
	{
		if( !b.contains( pos ) ) { delete live.take( pos ); }
	}
	for( auto it = b.begin(); it != b.end(); ++it )
	{
		TrackContentObject * block = live.value( it.key() );
		if( block && a.contains( it.key() ) && ModularProject::difference( a[it.key()], it.value() ).isEmpty() ) { continue; }
		if( block == NULL ) { block = track->createTCO( MidiTime( it.key() ) ); }
		else if( sameBlocks ) { block->addJournalCheckPoint(); }
		block->restoreState( it.value() );
	}
}


bool LiveSync::save( const QString & projectFile )
{
	const QString dir = QFileInfo( projectFile ).absoluteDir().filePath( ModularProject::defaultPartsDir( projectFile ) );
	if( m_timer.isActive() && dir == m_dir )
	{
		const QStringList errors = pull();
		if( !errors.isEmpty() )
		{
			// the person's work is always saved; the files with errors are set aside
			const ModularProject::Parts theirs = ModularProject::readParts( m_dir );
			QStringList changed;
			for( const QString & file : theirs.keys() ) { if( theirs[file] != m_baseTheirs.value( file ) ) { changed << file; } }
			keepAside( theirs, changed );
		}
	}
	const ModularProject::Parts parts = current();
	if( parts.contains( "error" ) )
	{
		// something the format cannot hold: a single file always can
		tell( tr( "Saved in a single file" ), QStringList( QString::fromUtf8( parts["error"] ) ), true );
		m_timer.stop();
		m_modular = false;
		DataFile whole( DataFile::SongProject );
		Engine::getSong()->saveTo( whole );
		return whole.writeFile( projectFile );
	}
	QString error;
	if( !ModularProject::writeParts( dir, parts, error ) )
	{
		tell( tr( "Project NOT saved" ), QStringList( error ), true );
		return false;
	}
	QSaveFile index( projectFile );
	const QByteArray text = ModularProject::indexFor( projectFile );
	if( !index.open( QIODevice::WriteOnly ) || index.write( text ) != text.size() || !index.commit() )
	{
		return false;
	}
	m_baseMine = m_baseTheirs = parts;
	m_lastErrors.clear();
	watch( projectFile );
	return true;
}


// conflicts/<when>/ keeps what an agent wrote and could not be used as it was
void LiveSync::keepAside( const ModularProject::Parts & parts, const QStringList & files )
{
	const QDir aside( QDir( m_dir ).filePath( "conflicts/" + QDateTime::currentDateTime().toString( "yyyyMMdd-HHmmss-zzz" ) ) );
	for( const QString & name : files )
	{
		if( !parts.contains( name ) ) { continue; }
		QDir().mkpath( QFileInfo( aside.filePath( name ) ).path() );
		QFile file( aside.filePath( name ) );
		if( file.open( QIODevice::WriteOnly ) ) { file.write( parts[name] ); }
	}
}


void LiveSync::ask( const ModularProject::Sides & sides, const QStringList & conflicts )
{
	QMessageBox * box = new QMessageBox( QMessageBox::Question, tr( "You and the agent changed the same thing" ),
		QStringList( conflicts.mid( 0, MaxLines ) ).join( "\n" ) + ( conflicts.size() > MaxLines ? "\n…" : "" ), QMessageBox::NoButton, gui->mainWindow() );
	box->setAttribute( Qt::WA_DeleteOnClose );
	box->setModal( false );
	QPushButton * mine = box->addButton( tr( "Keep mine" ), QMessageBox::RejectRole );
	QPushButton * theirs = box->addButton( tr( "Use the agent's" ), QMessageBox::AcceptRole );
	box->setDefaultButton( mine );
	connect( theirs, &QPushButton::clicked, this, [this, sides]() {
		const ModularProject::Parts now = current();
		QStringList places, errors;
		const ModularProject::Parts wanted = ModularProject::merge( { sides.baseMine, now, sides.baseTheirs, sides.theirs }, places, true );
		ModularProject::join( wanted, errors );
		if( errors.isEmpty() && !now.contains( "error" ) ) { apply( now, wanted ); }
	} );
	box->show();
}


// an agent asked with "lmms-ia sync": save what the person has and say how it went
void LiveSync::answer()
{
	const QDir box( QDir( m_dir ).filePath( ".sync" ) );
	QFile request( box.filePath( "request" ) );
	if( !request.open( QIODevice::ReadOnly ) ) { return; }
	const QString token = QString::fromUtf8( request.readAll() ).trimmed();
	request.remove();
	QStringList errors = signature() == m_seen ? m_lastErrors : pull();
	if( errors.isEmpty() && !Engine::getSong()->guiSaveProject() ) { errors << "LMMS could not save the project"; }
	QJsonObject out;
	out["token"] = token;
	out["errors"] = QJsonArray::fromStringList( errors );
	out["conflicts"] = QJsonArray::fromStringList( m_lastConflicts );
	m_lastConflicts.clear();
	QSaveFile result( box.filePath( "result" ) );
	if( result.open( QIODevice::WriteOnly ) )
	{
		result.write( QJsonDocument( out ).toJson() );
		result.commit();
	}
}


void LiveSync::tell( const QString & title, const QStringList & lines, bool problem )
{
	TextFloat::displayMessage( title, QStringList( lines.mid( 0, MaxLines ) ).join( "\n" ),
		embed::getIconPixmap( problem ? "error" : "project_file", 24, 24 ), problem ? 8000 : 2000 );
	for( const QString & line : lines ) { fprintf( stderr, "%s\n", line.toUtf8().constData() ); }
}
