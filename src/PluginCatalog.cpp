/*
 * PluginCatalog.cpp - which instruments and effects there are, and what each one takes
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "PluginCatalog.h"

#include <cstdio>
#include <functional>

#include <lilv/lilv.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

#include "ComboBoxModel.h"
#include "ConfigManager.h"
#include "Effect.h"
#include "EffectChain.h"
#include "EffectControls.h"
#include "Engine.h"
#include "Instrument.h"
#include "InstrumentBuilder.h"
#include "InstrumentTrack.h"
#include "PluginFactory.h"
#include "ProjectJournal.h"
#include "Song.h"


namespace
{

const char * const Rack = "carlarack";

QList<QDomElement> childrenOf( const QDomElement & parent, const QString & tag = QString() )
{
	QList<QDomElement> out;
	for( QDomElement e = parent.firstChildElement( tag ); !e.isNull(); e = e.nextSiblingElement( tag ) ) { out << e; }
	return out;
}

QDomElement textElement( QDomDocument & doc, const QString & tag, const QString & text )
{
	QDomElement out = doc.createElement( tag );
	out.appendChild( doc.createTextNode( text ) );
	return out;
}


// ---- LV2

QStringList lv2Folders()
{
	const QString path = QString::fromLocal8Bit( qgetenv( "LV2_PATH" ) );
	if( !path.isEmpty() ) { return path.split( ':', QString::SkipEmptyParts ); }
	return QStringList() << QDir::homePath() + "/.lv2" << "/usr/local/lib/lv2" << "/usr/lib/lv2";
}

QString text( LilvNode * node )
{
	const QString out = node ? QString::fromUtf8( lilv_node_as_string( node ) ) : QString();
	lilv_node_free( node );
	return out;
}

double number( LilvNode * node, double otherwise )
{
	const double out = node && ( lilv_node_is_float( node ) || lilv_node_is_int( node ) ) ? lilv_node_as_float( node ) : otherwise;
	lilv_node_free( node );
	return out;
}

PluginCatalog::Lv2 described( LilvWorld * world, const LilvPlugin * plugin )
{
	PluginCatalog::Lv2 out;
	out.uri = QString::fromUtf8( lilv_node_as_uri( lilv_plugin_get_uri( plugin ) ) );
	out.name = text( lilv_plugin_get_name( plugin ) );
	char * folder = lilv_node_get_path( lilv_plugin_get_bundle_uri( plugin ), NULL );
	out.manifest = QString::fromUtf8( folder ) + "manifest.ttl";
	lilv_free( folder );
	LilvNode * control = lilv_new_uri( world, LILV_URI_CONTROL_PORT );
	LilvNode * input = lilv_new_uri( world, LILV_URI_INPUT_PORT );
	int index = 0;		// Carla counts the control ports only
	for( uint32_t i = 0; i < lilv_plugin_get_num_ports( plugin ); ++i )
	{
		const LilvPort * port = lilv_plugin_get_port_by_index( plugin, i );
		if( !lilv_port_is_a( plugin, port, control ) ) { continue; }
		PluginCatalog::Knob knob;
		knob.index = index++;
		if( !lilv_port_is_a( plugin, port, input ) ) { continue; }
		knob.name = text( lilv_port_get_name( plugin, port ) );
		knob.symbol = QString::fromUtf8( lilv_node_as_string( lilv_port_get_symbol( plugin, port ) ) );
		LilvNode * initial = NULL, * low = NULL, * high = NULL;
		lilv_port_get_range( plugin, port, &initial, &low, &high );
		knob.low = number( low, 0 );
		knob.high = number( high, 1 );
		knob.initial = number( initial, knob.low );
		out.knobs << knob;
	}
	lilv_node_free( control );
	lilv_node_free( input );
	return out;
}

// reads every plugin in full, which takes seconds: only to list them
QList<PluginCatalog::Lv2> lv2Instruments()
{
	QList<PluginCatalog::Lv2> found;
	LilvWorld * world = lilv_world_new();
	lilv_world_load_all( world );
	const LilvPlugins * plugins = lilv_world_get_all_plugins( world );
	LILV_FOREACH( plugins, i, plugins )
	{
		const LilvPlugin * plugin = lilv_plugins_get( plugins, i );
		const LilvPluginClass * kind = lilv_plugin_get_class( plugin );
		if( kind && QByteArray( lilv_node_as_uri( lilv_plugin_class_get_uri( kind ) ) ).endsWith( "#InstrumentPlugin" ) )
		{
			found << described( world, plugin );
		}
	}
	lilv_world_free( world );
	return found;
}

// the only plugin that has that name among those of a folder, or of all of them if it is empty
PluginCatalog::Lv2 lookFor( const QString & wanted, const QString & bundle )
{
	PluginCatalog::Lv2 out;
	LilvWorld * world = lilv_world_new();
	if( bundle.isEmpty() ) { lilv_world_load_all( world ); }
	else
	{
		LilvNode * place = lilv_new_file_uri( world, NULL, ( bundle + "/" ).toUtf8().constData() );
		lilv_world_load_bundle( world, place );
		lilv_node_free( place );
	}
	const LilvPlugins * plugins = lilv_world_get_all_plugins( world );
	LILV_FOREACH( plugins, i, plugins )
	{
		const LilvPlugin * plugin = lilv_plugins_get( plugins, i );
		const QString uri = QString::fromUtf8( lilv_node_as_uri( lilv_plugin_get_uri( plugin ) ) );
		if( uri == wanted || uri.section( '/', -1 ) == wanted )
		{
			out = described( world, plugin );
			break;
		}
	}
	lilv_world_free( world );
	return out;
}

QDomElement parameter( QDomDocument & doc, const PluginCatalog::Knob & knob, const QString & value )
{
	QDomElement out = doc.createElement( "Parameter" );
	out.appendChild( textElement( doc, "Index", QString::number( knob.index ) ) );
	out.appendChild( textElement( doc, "Name", knob.name ) );
	out.appendChild( textElement( doc, "Symbol", knob.symbol ) );
	out.appendChild( textElement( doc, "Value", value ) );
	return out;
}

QDomElement rackWith( QDomDocument & doc, const PluginCatalog::Lv2 & plugin )
{
	QDomElement project = doc.createElement( "CARLA-PROJECT" ), box = doc.createElement( "Plugin" ),
		info = doc.createElement( "Info" ), data = doc.createElement( "Data" );
	project.setAttribute( "VERSION", "2.5" );
	project.appendChild( box );
	box.appendChild( info );
	box.appendChild( data );
	info.appendChild( textElement( doc, "Type", "LV2" ) );
	info.appendChild( textElement( doc, "Name", plugin.name ) );
	info.appendChild( textElement( doc, "URI", plugin.uri ) );
	data.appendChild( textElement( doc, "Active", "Yes" ) );
	data.appendChild( textElement( doc, "ControlChannel", "1" ) );
	for( const PluginCatalog::Knob & knob : plugin.knobs ) { data.appendChild( parameter( doc, knob, QString::number( knob.initial, 'g', 7 ) ) ); }
	return project;
}

QDomElement onlyPlugin( const QDomElement & instrument )
{
	const QList<QDomElement> plugins = childrenOf( instrument.firstChildElement().firstChildElement( "CARLA-PROJECT" ), "Plugin" );
	return plugins.size() == 1 ? plugins[0] : QDomElement();
}


// ---- what LMMS brings: asked to a process of its own and remembered

QString program()
{
	return QCoreApplication::applicationDirPath() + "/lmms";
}

QJsonObject askLmms( const QString & name, QString & error )
{
	const QFileInfo binary( program() );
	const QString folder = QStandardPaths::writableLocation( QStandardPaths::GenericCacheLocation ) + "/lmms-ia/";
	QString key = name;
	QFile cached( folder + key.replace( '/', '_' ) + QString( "-%1.json" ).arg( binary.lastModified().toMSecsSinceEpoch() ) );
	if( cached.open( QIODevice::ReadOnly ) )
	{
		const QJsonObject known = QJsonDocument::fromJson( cached.readAll() ).object();
		if( !known.isEmpty() ) { return known; }
	}
	QProcess process;
	process.start( program(), QStringList() << "describe" << name );
	if( !process.waitForFinished( 20000 ) )
	{
		error = "\"" + name + "\" could not be started";
		return QJsonObject();
	}
	const QByteArray printed = process.readAllStandardOutput();
	const QByteArray json = printed.mid( printed.indexOf( "\n{" ) + 1 );
	const QJsonObject out = QJsonDocument::fromJson( json ).object();
	if( out.isEmpty() )
	{
		error = "there is no \"" + name + "\"; \"lmms-ia plugins\" lists what there is";
		return out;
	}
	QDir().mkpath( folder );
	QSaveFile store( cached.fileName() );
	if( store.open( QIODevice::WriteOnly ) )
	{
		store.write( json );
		store.commit();
	}
	return out;
}

QDomElement elementOf( QDomDocument & doc, const QString & xml )
{
	QDomDocument inner;
	inner.setContent( xml );
	return doc.importNode( inner.documentElement(), true ).toElement();
}


// ---- inside that process

// name -> value, named as the JSON of a project names them
QMap<QString, QString> valuesOf( const QDomElement & e )
{
	QMap<QString, QString> out;
	const QDomNamedNodeMap attributes = e.attributes();
	for( int i = 0; i < attributes.count(); ++i ) { out[attributes.item( i ).nodeName()] = attributes.item( i ).nodeValue(); }
	for( const QDomElement & child : childrenOf( e ) )
	{
		if( child.hasAttribute( "value" ) ) { out[child.tagName()] = child.attribute( "value" ); }
		else if( child.hasAttribute( "data" ) ) { out[child.tagName()] = child.attribute( "data" ); }
		else if( child.firstChildElement( "data" ).hasAttribute( "value" ) ) { out[child.tagName()] = child.firstChildElement( "data" ).attribute( "value" ); }
	}
	return out;
}

// 0.4 and not 0.40000001
double plain( float value ) { return QString::number( value, 'g', 6 ).toDouble(); }

// moves each knob to see under which name it is stored
QJsonObject knobsOf( QObject * owner, const std::function<QDomElement()> & save )
{
	QJsonObject out;
	const QMap<QString, QString> before = valuesOf( save() );
	for( AutomatableModel * model : owner->findChildren<AutomatableModel *>() )
	{
		const float old = model->value<float>(), low = model->minValue<float>(), high = model->maxValue<float>();
		if( low == high ) { continue; }
		model->setValue( old == high ? low : high );
		const QMap<QString, QString> after = valuesOf( save() );
		model->setValue( old );
		QStringList moved;
		for( const QString & name : after.keys() ) { if( after[name] != before.value( name ) && !out.contains( name ) ) { moved << name; } }
		if( moved.size() != 1 || moved[0] == "version" ) { continue; }
		QJsonObject knob;
		knob["label"] = model->displayName();
		knob["default"] = plain( before.value( moved[0] ).toFloat() );
		knob["min"] = plain( low );
		knob["max"] = plain( high );
		if( ComboBoxModel * choice = dynamic_cast<ComboBoxModel *>( model ) )
		{
			QStringList texts;
			for( int i = 0; i < choice->size(); ++i ) { texts << QString( "%1 %2" ).arg( i ).arg( choice->itemText( i ) ); }
			knob["choices"] = texts.join( ", " );
		}
		out[moved[0]] = knob;
	}
	return out;
}

QString xmlOf( const QDomElement & element )
{
	QDomDocument doc;
	doc.appendChild( doc.importNode( element, true ) );
	return doc.toString( -1 );
}

typedef Plugin::Descriptor::SubPluginFeatures::Key Key;

QList<Key> effectKeys()
{
	QList<Key> out;
	for( const Plugin::Descriptor * one : pluginFactory->descriptors( Plugin::Effect ) )
	{
		if( one->subPluginFeatures ) { one->subPluginFeatures->listSubPluginKeys( one, out ); }
		else { out << Key( one, one->name ); }
	}
	return out;
}

QString effectNameOf( const Key & key )
{
	const QString name = QString::fromUtf8( key.desc->name );
	return key.attributes.contains( "plugin" ) ? name + "/" + key.attributes["plugin"] : name;
}

QJsonObject described( const QString & name )
{
	QJsonObject out;
	QDomDocument doc;
	QDomElement root = doc.createElement( "root" );
	if( pluginFactory->pluginInfo( name.toUtf8() ).descriptor && pluginFactory->pluginInfo( name.toUtf8() ).descriptor->type == Plugin::Instrument )
	{
		InstrumentTrack * track = dynamic_cast<InstrumentTrack *>( Track::create( Track::InstrumentTrack, Engine::getSong() ) );
		Instrument * instrument = track->loadInstrument( name );
		const auto save = [&]() { return instrument->saveState( doc, root ); };
		out["track"] = xmlOf( track->saveState( doc, root ) );
		out["knobs"] = knobsOf( instrument, save );
		return out;
	}
	for( const Key & key : effectKeys() )
	{
		if( effectNameOf( key ) != name ) { continue; }
		EffectChain * chain = new EffectChain( NULL );
		Effect * effect = Effect::instantiate( key.desc->name, chain, const_cast<Key *>( &key ) );
		if( effect == NULL || !effect->isOkay() ) { return out; }
		chain->appendEffect( effect );
		const QDomElement saved = chain->saveState( doc, root );
		out["effect"] = xmlOf( saved.firstChildElement( "effect" ) );
		out["title"] = key.name;
		out["knobs"] = knobsOf( effect->controls(), [&]() { return effect->controls()->saveState( doc, root ); } );
		return out;
	}
	return out;
}


// ---- commands

void say( const QString & text ) { printf( "%s\n", text.toUtf8().constData() ); }

void startEngine()
{
	ConfigManager::inst()->loadConfigFile();
	Engine::init( true );
	Engine::projectJournal()->setJournalling( false );
}

int list( const QString & wanted )
{
	QString heading = "Instruments of LMMS (\"instrument\"):";
	const auto print = [&]( const QString & name, const QString & title ) {
		if( !( name + " " + title ).contains( wanted, Qt::CaseInsensitive ) ) { return; }
		if( !heading.isEmpty() ) { say( heading ); }
		heading.clear();
		say( "  " + name + ( title.isEmpty() || title == name ? QString() : "  (" + title + ")" ) );
	};
	QStringList names;
	for( const Plugin::Descriptor * one : pluginFactory->descriptors( Plugin::Instrument ) ) { names << QString::fromUtf8( one->name ); }
	names.sort();
	for( const QString & name : names ) { print( name, QString::fromUtf8( pluginFactory->pluginInfo( name.toUtf8() ).descriptor->displayName ) ); }
	heading = "LV2 instruments (\"instrument\": \"carlarack\", \"plugin\"):";
	for( const PluginCatalog::Lv2 & one : lv2Instruments() ) { print( one.shortName(), one.name ); }
	heading = "Effects:";
	for( const Key & key : effectKeys() ) { print( effectNameOf( key ), key.name ); }
	return EXIT_SUCCESS;
}

int show( const QString & name )
{
	QJsonObject knobs;
	const PluginCatalog::Lv2 lv2 = PluginCatalog::lv2( name );
	if( !lv2.uri.isEmpty() )
	{
		say( "{ \"type\": \"instrument\", \"instrument\": \"carlarack\", \"plugin\": \"" + lv2.shortName() + "\" }" );
		for( const PluginCatalog::Knob & knob : lv2.knobs )
		{
			if( knob.symbol != "polyphony" ) { knobs[knob.name] = QJsonObject{ { "default", plain( knob.initial ) }, { "min", plain( knob.low ) }, { "max", plain( knob.high ) } }; }
		}
	}
	else
	{
		QString error;
		const QJsonObject known = askLmms( name, error );
		if( known.isEmpty() ) { return -1; }
		say( known.contains( "track" ) ? "{ \"type\": \"instrument\", \"instrument\": \"" + name + "\" }" : "effect { \"name\": \"" + name + "\" }" );
		knobs = known["knobs"].toObject();
	}
	for( const QString & knob : knobs.keys() )
	{
		say( "  \"" + knob + "\": " + QString::fromUtf8( QJsonDocument( knobs[knob].toObject() ).toJson( QJsonDocument::Compact ) ) );
	}
	return EXIT_SUCCESS;
}

}	// namespace


PluginCatalog::Lv2 PluginCatalog::lv2( const QString & uriOrName )
{
	struct Known
	{
		QString signature;
		Lv2 plugin;
	} ;
	static QMap<QString, Known> known;
	Known & one = known[uriOrName];
	const bool found = !one.plugin.uri.isEmpty();
	if( !one.signature.isEmpty() && one.signature == ( found ? fileSignature( one.plugin.manifest ) : lv2Signature() ) ) { return one.plugin; }

	one.plugin = Lv2();
	for( const QString & folder : lv2Folders() )
	{
		const QString bundle = folder + "/" + uriOrName.section( '/', -1 ) + ".lv2";
		if( one.plugin.uri.isEmpty() && QFileInfo::exists( bundle + "/manifest.ttl" ) ) { one.plugin = lookFor( uriOrName, bundle ); }
	}
	if( one.plugin.uri.isEmpty() ) { one.plugin = lookFor( uriOrName, QString() ); }
	one.signature = one.plugin.uri.isEmpty() ? lv2Signature() : fileSignature( one.plugin.manifest );
	return one.plugin;
}


QString PluginCatalog::fileSignature( const QString & manifest )
{
	const QFileInfo file( manifest );
	return file.exists() ? QString( "%1 %2" ).arg( file.canonicalFilePath() ).arg( file.lastModified().toMSecsSinceEpoch() ) : QString();
}


QString PluginCatalog::lv2Signature()
{
	QStringList out;
	for( const QString & folder : lv2Folders() )
	{
		for( const QFileInfo & bundle : QDir( folder ).entryInfoList( QDir::Dirs | QDir::NoDotAndDotDot ) ) { out << fileSignature( bundle.filePath() + "/manifest.ttl" ); }
	}
	return out.join( '\n' );
}


QDomElement PluginCatalog::track( QDomDocument & doc, const QString & instrument, const QString & plugin, QString & error )
{
	const QJsonObject known = askLmms( instrument, error );
	if( known.isEmpty() ) { return QDomElement(); }
	if( !known.contains( "track" ) )
	{
		error = "\"" + instrument + "\" is an effect, not an instrument";
		return QDomElement();
	}
	const QDomElement out = elementOf( doc, known["track"].toString() );
	if( instrument == Rack )
	{
		const Lv2 found = lv2( plugin );
		if( found.uri.isEmpty() )
		{
			error = "the LV2 instrument \"" + plugin + "\" is not installed; \"lmms-ia plugins\" lists what there is";
			return QDomElement();
		}
		QDomElement rack = out.firstChildElement( "instrumenttrack" ).firstChildElement( "instrument" ).firstChildElement();
		while( rack.hasChildNodes() ) { rack.removeChild( rack.firstChild() ); }
		rack.appendChild( rackWith( doc, found ) );
	}
	return out;
}


QDomElement PluginCatalog::effect( QDomDocument & doc, const QString & name, QString & error )
{
	const QJsonObject known = askLmms( name, error );
	if( !known.isEmpty() && !known.contains( "effect" ) ) { error = "\"" + name + "\" is an instrument, not an effect"; }
	return known.contains( "effect" ) ? elementOf( doc, known["effect"].toString() ) : QDomElement();
}


bool PluginCatalog::needsRefit( const QDomElement & instrument )
{
	const QDomElement plugin = onlyPlugin( instrument );
	const QString uri = plugin.firstChildElement( "Info" ).firstChildElement( "URI" ).text();
	const Lv2 installed = uri.isEmpty() ? Lv2() : lv2( uri );
	if( installed.uri.isEmpty() ) { return false; }
	QSet<QString> before, now;
	for( const QDomElement & p : childrenOf( plugin.firstChildElement( "Data" ), "Parameter" ) ) { before << p.firstChildElement( "Symbol" ).text() + "\n" + p.firstChildElement( "Name" ).text(); }
	for( const Knob & knob : installed.knobs ) { now << knob.symbol + "\n" + knob.name; }
	return before != now;
}


void PluginCatalog::refit( const QDomElement & instrument )
{
	const QDomElement plugin = onlyPlugin( instrument );
	const Lv2 installed = lv2( plugin.firstChildElement( "Info" ).firstChildElement( "URI" ).text() );
	if( installed.uri.isEmpty() ) { return; }
	QDomElement data = plugin.firstChildElement( "Data" );
	QDomDocument doc = data.ownerDocument();
	QMap<QString, QString> values;
	for( const QDomElement & p : childrenOf( data, "Parameter" ) )
	{
		values[p.firstChildElement( "Name" ).text()] = p.firstChildElement( "Value" ).text();
		data.removeChild( p );
	}
	for( const Knob & knob : installed.knobs )
	{
		data.appendChild( parameter( doc, knob, values.value( knob.name, QString::number( knob.initial, 'g', 7 ) ) ) );
	}
}


bool PluginCatalog::isCommand( const QString & action )
{
	return QStringList( { "plugins", "describe", "instrument" } ).contains( action );
}


int PluginCatalog::commandLine( const QString & action, const QStringList & arguments )
{
	if( action == "instrument" ) { return InstrumentBuilder::commandLine( arguments ); }
	if( action == "describe" )
	{
		startEngine();
		const QJsonObject out = described( arguments.value( 0 ) );
		if( !out.isEmpty() ) { printf( "\n%s", QJsonDocument( out ).toJson( QJsonDocument::Compact ).constData() ); }
		fflush( stdout );
		_Exit( out.isEmpty() );		// some plugins crash when LMMS closes
	}
	if( arguments.size() == 1 && show( arguments[0] ) == EXIT_SUCCESS ) { return EXIT_SUCCESS; }
	startEngine();
	list( arguments.join( ' ' ) );
	fflush( stdout );
	_Exit( EXIT_SUCCESS );
}
