/*
 * ModularProject.cpp - a project stored as a short .mmp index plus JSON parts
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ModularProject.h"

#include <algorithm>
#include <cstdio>
#include <functional>

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>

#include "DataFile.h"
#include "PluginCatalog.h"


namespace
{

const int Step = 12;			// ticks of a semiquaver
const int StepsPerBeatRow = 16;
const QString Hole = "@";		// in internal XML: this value lives in the JSON
const QString HitChars = "xoX-+=abcdefghijklmnpqrstuvwyz";
const char * const NoteNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };


struct Problem
{
	QString text;
} ;

void fail( const QString & text )
{
	throw Problem{ text };
}


// ---- JSON written so that a bar of music takes one line

// LMMS works with floats: 0.419999986886978 is its way of writing 0.42
QString numberText( double value )
{
	const float single = float( value );
	for( int digits = 6; value != qRound64( value ) && digits < 9; ++digits )
	{
		const QString text = QString::number( value, 'g', digits );
		if( text.toFloat() == single && qAbs( text.toDouble() - value ) <= 1e-7 * qAbs( value ) ) { return text; }
	}
	return QString::number( value, 'g', QLocale::FloatingPointShortest );
}

QJsonValue numberOrText( const QString & text )
{
	bool ok = false;
	const double value = text.toDouble( &ok );
	return ok && qIsFinite( value ) ? QJsonValue( value ) : QJsonValue( text );
}

QString valueText( const QJsonValue & value )
{
	return value.isDouble() ? numberText( value.toDouble() ) :
		value.isBool() ? QString( value.toBool() ? "1" : "0" ) : value.toString();
}

QString quoted( const QString & text )
{
	const QByteArray json = QJsonDocument( QJsonArray() << text ).toJson( QJsonDocument::Compact );
	return QString::fromUtf8( json.mid( 1, json.size() - 2 ) );
}

QString compact( const QJsonValue & value )
{
	if( value.isArray() )
	{
		QStringList items;
		for( const QJsonValue & item : value.toArray() ) { items << compact( item ); }
		return "[" + items.join( ", " ) + "]";
	}
	if( value.isObject() )
	{
		const QJsonObject object = value.toObject();
		QStringList items;
		for( auto it = object.begin(); it != object.end(); ++it )
		{
			items << quoted( it.key() ) + ": " + compact( it.value() );
		}
		return items.isEmpty() ? "{}" : "{ " + items.join( ", " ) + " }";
	}
	return value.isDouble() ? numberText( value.toDouble() ) : value.isBool() ?
		( value.toBool() ? "true" : "false" ) : value.isNull() ? "null" : quoted( value.toString() );
}

int ticksOf( const QJsonValue & value );

// keys a reader wants first; the others follow in alphabetical order
int keyRank( const QString & key )
{
	static const QStringList order = { "format", "name", "tempo", "type", "instrument", "bar", "bars", "at", "volume",
		"pan", "channel", "muted", "knobs", "plugin", "hits", "beats", "tracks", "drums", "channels", "effects", "points", "blocks", "notes" };
	const int index = order.indexOf( key );
	return index < 0 ? order.indexOf( "effects" ) * 10 + 5 : index * 10;
}

QString pretty( const QJsonValue & value, const QString & indent = QString(), const QString & key = QString() )
{
	const QString deeper = indent + "  ";
	if( value.isArray() && key == "notes" )
	{
		QString text = "[";
		int bar = -1;
		for( const QJsonValue & note : value.toArray() )
		{
			const int now = ticksOf( note.toArray().at( 0 ) ) / ( StepsPerBeatRow * Step );
			text += ( bar < 0 ? "" : "," ) + ( now == bar ? " " : "\n" + deeper ) + compact( note );
			bar = now;
		}
		return text + ( bar < 0 ? "]" : "\n" + indent + "]" );
	}
	const QString line = compact( value );
	const bool structured = value.isArray() || ( value.isObject() && !indent.isEmpty() );
	if( !( value.isArray() || value.isObject() ) || ( structured && line.size() < 110 && !line.contains( "\"notes\"" ) ) )
	{
		return line;
	}
	QStringList items;
	if( value.isArray() )
	{
		for( const QJsonValue & item : value.toArray() ) { items << deeper + pretty( item, deeper ); }
		return "[\n" + items.join( ",\n" ) + "\n" + indent + "]";
	}
	const QJsonObject object = value.toObject();
	QStringList keys = object.keys();
	std::stable_sort( keys.begin(), keys.end(), []( const QString & a, const QString & b ) { return keyRank( a ) < keyRank( b ); } );
	for( const QString & name : keys )
	{
		items << deeper + quoted( name ) + ": " + pretty( object[name], deeper, name );
	}
	return "{\n" + items.join( ",\n" ) + "\n" + indent + "}";
}

QByteArray fileJson( const QJsonObject & object )
{
	return ( pretty( object ) + "\n" ).toUtf8();
}

QJsonObject parsed( const ModularProject::Parts & parts, const QString & file )
{
	if( !parts.contains( file ) )
	{
		fail( file + ": the file is missing" );
	}
	QJsonParseError error;
	const QByteArray & text = parts[file];
	const QJsonDocument doc = QJsonDocument::fromJson( text, &error );
	if( error.error != QJsonParseError::NoError )
	{
		fail( QString( "%1:%2: %3" ).arg( file ).arg( text.left( error.offset ).count( '\n' ) + 1 ).arg( error.errorString() ) );
	}
	if( !doc.isObject() )
	{
		fail( file + ":1: must be an object { }" );
	}
	return doc.object();
}


// ---- positions and notes

// whole semiquavers as a number; "5+4" is five semiquavers and four ticks
QJsonValue stepsOf( int ticks )
{
	return ticks >= 0 && ticks % Step ? QJsonValue( QString( "%1+%2" ).arg( ticks / Step ).arg( ticks % Step ) ) : QJsonValue( ticks / Step );
}

int ticksOf( const QJsonValue & value )
{
	if( value.isDouble() && value.toDouble() == value.toInt( -1 ) )
	{
		return value.toInt() * Step;
	}
	static const QRegularExpression form( "^(\\d+)\\+(\\d+)$" );
	const QRegularExpressionMatch match = form.match( value.toString() );
	if( !match.hasMatch() )
	{
		fail( "a position is a whole number of semiquavers or \"5+4\" (plus ticks), not " + compact( value ) );
	}
	return match.captured( 1 ).toInt() * Step + match.captured( 2 ).toInt();
}

QString keyName( int key )
{
	return QString( "%1%2" ).arg( NoteNames[key % 12] ).arg( key / 12 );
}

int keyNumber( const QString & text )
{
	static const QRegularExpression form( "^([A-G]#?)(\\d)$" );
	const QRegularExpressionMatch match = form.match( text );
	for( int i = 0; match.hasMatch() && i < 12; ++i )
	{
		if( match.captured( 1 ) == NoteNames[i] )
		{
			return i + 12 * match.captured( 2 ).toInt();
		}
	}
	fail( "unknown note \"" + text + "\"; write it like E4 or F#3" );
	return 0;
}

// automation leaves decimals even where a person would write none
void between( const QJsonValue & value, double low, double high, const QString & what )
{
	if( !value.isDouble() || value.toDouble() < low || value.toDouble() > high )
	{
		fail( QString( "%1 must be a number from %2 to %3, not %4" ).arg( what ).arg( low ).arg( high ).arg( compact( value ) ) );
	}
}

int integer( const QJsonValue & value, int low, int high, const QString & what )
{
	if( !value.isDouble() || value.toDouble() != value.toInt( low - 1 ) || value.toInt() < low || value.toInt() > high )
	{
		fail( QString( "%1 must be a whole number from %2 to %3, not %4" ).arg( what ).arg( low ).arg( high ).arg( compact( value ) ) );
	}
	return value.toInt();
}

void allowKeys( const QJsonObject & object, const QStringList & keys )
{
	for( const QString & key : object.keys() )
	{
		if( !keys.contains( key ) )
		{
			fail( "unknown field \"" + key + "\"; allowed: " + keys.join( ", " ) );
		}
	}
}

QList<QDomElement> children( const QDomElement & parent, const QString & tag = QString() )
{
	QList<QDomElement> found;
	for( QDomElement e = parent.firstChildElement( tag ); !e.isNull(); e = e.nextSiblingElement( tag ) ) { found << e; }
	return found;
}

// [at, "E4", length, volume, pan, {"bend": …}]; length "step" is a beat editor hit
QJsonArray noteJson( const QDomElement & note )
{
	const int length = note.attribute( "len" ).toInt();
	QJsonArray out;
	out << stepsOf( note.attribute( "pos" ).toInt() ) << keyName( note.attribute( "key" ).toInt() )
		<< ( length == -192 ? QJsonValue( "step" ) : stepsOf( length ) ) << note.attribute( "vol" ).toInt();
	const int pan = note.attribute( "pan" ).toInt();
	const QDomElement curve = note.firstChildElement();
	if( pan || !curve.isNull() )
	{
		out << pan;
	}
	if( !curve.isNull() )
	{
		QJsonArray points;
		for( const QDomElement & time : children( curve, "time" ) )
		{
			points << ( QJsonArray() << stepsOf( time.attribute( "pos" ).toInt() ) << numberOrText( time.attribute( "value" ) ) );
		}
		QJsonObject bend;
		bend["bend"] = points;
		for( const char * name : { "len", "mute", "name", "prog", "tens", "pos" } )
		{
			bend[name] = curve.attribute( name );
		}
		QJsonArray targets;
		for( const QDomElement & object : children( curve, "object" ) ) { targets << object.attribute( "id" ); }
		if( !targets.isEmpty() ) { bend["targets"] = targets; }
		out << bend;
	}
	return out;
}

QDomElement noteXml( QDomDocument & doc, const QJsonValue & value )
{
	const QJsonArray note = value.toArray();
	if( note.size() < 4 || note.size() > 6 )
	{
		fail( "a note is [at, \"E4\", length, volume] plus an optional pan, not " + compact( value ) );
	}
	QDomElement out = doc.createElement( "note" );
	out.setAttribute( "pos", ticksOf( note[0] ) );
	out.setAttribute( "key", keyNumber( note[1].toString() ) );
	out.setAttribute( "len", note[2].toString() == "step" ? -192 : ticksOf( note[2] ) );
	out.setAttribute( "vol", integer( note[3], 0, 200, "the volume of a note" ) );
	out.setAttribute( "pan", note.size() > 4 ? integer( note[4], -100, 100, "the pan of a note" ) : 0 );
	if( note.size() > 5 )
	{
		const QJsonObject bend = note[5].toObject();
		allowKeys( bend, { "bend", "len", "mute", "name", "prog", "tens", "pos", "targets" } );
		QDomElement curve = doc.createElement( "detuning" );
		for( const char * name : { "len", "mute", "name", "prog", "tens", "pos" } )
		{
			curve.setAttribute( name, valueText( bend[name] ) );
		}
		for( const QJsonValue & point : bend["bend"].toArray() )
		{
			QDomElement time = doc.createElement( "time" );
			time.setAttribute( "pos", ticksOf( point.toArray().at( 0 ) ) );
			time.setAttribute( "value", valueText( point.toArray().at( 1 ) ) );
			curve.appendChild( time );
		}
		for( const QJsonValue & id : bend["targets"].toArray() )
		{
			QDomElement object = doc.createElement( "object" );
			object.setAttribute( "id", valueText( id ) );
			curve.appendChild( object );
		}
		out.appendChild( curve );
	}
	return out;
}

bool plainHit( const QDomElement & note )
{
	return note.attribute( "len" ) == "-192" && note.attribute( "key" ) == "57" && note.attribute( "pan" ).toInt() == 0 &&
		note.attribute( "pos" ).toInt() % Step == 0 && note.firstChildElement().isNull();
}

QJsonArray notesJson( const QDomElement & pattern )
{
	QList<QDomElement> notes = children( pattern, "note" );
	std::stable_sort( notes.begin(), notes.end(), []( const QDomElement & a, const QDomElement & b ) {
		return qMakePair( a.attribute( "pos" ).toInt(), a.attribute( "key" ).toInt() ) < qMakePair( b.attribute( "pos" ).toInt(), b.attribute( "key" ).toInt() ); } );
	QJsonArray out;
	for( const QDomElement & note : notes ) { out << noteJson( note ); }
	return out;
}


// ---- blocks of the song editor

int positionOf( const QJsonObject & block, int barTicks )
{
	return ( integer( block["bar"], 1, 100000, "bar" ) - 1 ) * barTicks + ( block.contains( "at" ) ? ticksOf( block["at"] ) : 0 );
}

void putPosition( QJsonObject & block, int ticks, int barTicks )
{
	block["bar"] = ticks / barTicks + 1;
	if( ticks % barTicks ) { block["at"] = stepsOf( ticks % barTicks ); }
}

QJsonObject patternJson( const QDomElement & pattern, int barTicks )
{
	QJsonObject out;
	out["name"] = pattern.attribute( "name" );
	putPosition( out, pattern.attribute( "pos" ).toInt(), barTicks );
	if( pattern.attribute( "muted" ).toInt() ) { out["muted"] = true; }
	if( pattern.attribute( "type" ) == "0" ) { out["type"] = "steps"; }
	if( pattern.attribute( "steps" ).toInt() != 16 ) { out["steps"] = pattern.attribute( "steps" ).toInt(); }
	out["notes"] = notesJson( pattern );
	return out;
}

QDomElement patternXml( QDomDocument & doc, const QJsonObject & block, int barTicks )
{
	allowKeys( block, { "name", "bar", "at", "muted", "type", "steps", "notes" } );
	QDomElement out = doc.createElement( "pattern" );
	out.setAttribute( "type", block["type"].toString() == "steps" ? 0 : 1 );
	out.setAttribute( "name", block["name"].toString() );
	out.setAttribute( "pos", positionOf( block, barTicks ) );
	out.setAttribute( "muted", block["muted"].toBool() ? 1 : 0 );
	out.setAttribute( "steps", block.contains( "steps" ) ? integer( block["steps"], 1, 4096, "steps" ) : 16 );
	if( !block["notes"].isArray() )
	{
		fail( "\"notes\" must be a list" );
	}
	for( const QJsonValue & note : block["notes"].toArray() ) { out.appendChild( noteXml( doc, note ) ); }
	return out;
}

QJsonObject automationJson( const QDomElement & pattern, int barTicks )
{
	QJsonObject out;
	out["name"] = pattern.attribute( "name" );
	putPosition( out, pattern.attribute( "pos" ).toInt(), barTicks );
	out["length"] = stepsOf( pattern.attribute( "len" ).toInt() );
	static const char * const curves[] = { "steps", "linear", "cubic" };
	const int curve = pattern.attribute( "prog" ).toInt();
	out["curve"] = QString( curves[qBound( 0, curve, 2 )] );
	if( pattern.attribute( "tens" ).toDouble() != 1 ) { out["tension"] = numberOrText( pattern.attribute( "tens" ) ); }
	if( pattern.attribute( "mute" ).toInt() ) { out["muted"] = true; }
	QJsonArray points, targets;
	for( const QDomElement & time : children( pattern, "time" ) )
	{
		points << ( QJsonArray() << stepsOf( time.attribute( "pos" ).toInt() ) << numberOrText( time.attribute( "value" ) ) );
	}
	for( const QDomElement & object : children( pattern, "object" ) ) { targets << numberOrText( object.attribute( "id" ) ); }
	out["points"] = points;
	out["targets"] = targets;
	return out;
}

QDomElement automationXml( QDomDocument & doc, const QJsonObject & block, int barTicks )
{
	allowKeys( block, { "name", "bar", "at", "length", "curve", "tension", "muted", "points", "targets" } );
	const int curve = QStringList( { "steps", "linear", "cubic" } ).indexOf( block["curve"].toString( "steps" ) );
	if( curve < 0 )
	{
		fail( "\"curve\" is steps, linear or cubic" );
	}
	QDomElement out = doc.createElement( "automationpattern" );
	out.setAttribute( "name", block["name"].toString() );
	out.setAttribute( "pos", positionOf( block, barTicks ) );
	out.setAttribute( "len", ticksOf( block["length"] ) );
	out.setAttribute( "prog", curve );
	out.setAttribute( "tens", block.contains( "tension" ) ? valueText( block["tension"] ) : QString( "1" ) );
	out.setAttribute( "mute", block["muted"].toBool() ? 1 : 0 );
	for( const QJsonValue & point : block["points"].toArray() )
	{
		if( point.toArray().size() != 2 || !point.toArray().at( 1 ).isDouble() )
		{
			fail( "a point is [at, value], not " + compact( point ) );
		}
		QDomElement time = doc.createElement( "time" );
		time.setAttribute( "pos", ticksOf( point.toArray().at( 0 ) ) );
		time.setAttribute( "value", valueText( point.toArray().at( 1 ) ) );
		out.appendChild( time );
	}
	for( const QJsonValue & id : block["targets"].toArray() )
	{
		QDomElement object = doc.createElement( "object" );
		object.setAttribute( "id", valueText( id ) );
		out.appendChild( object );
	}
	return out;
}


// ---- values: a hole is left in the XML and the value goes to the JSON

// LMMS stores a value as an attribute, or as a child element when it is automated
bool holds( const QDomElement & e, const QString & name )
{
	return e.hasAttribute( name ) || e.firstChildElement( name ).hasAttribute( "value" );
}

QString takeValue( QDomElement e, const QString & name )
{
	QDomElement child = e.firstChildElement( name );
	const bool nested = child.hasAttribute( "value" );
	QDomElement owner = nested ? child : e;
	const QString key = nested ? QString( "value" ) : name;
	const QString value = owner.attribute( key );
	owner.setAttribute( key, Hole );
	return value;
}

void putValue( QDomElement e, const QString & name, const QString & value )
{
	QDomElement child = e.firstChildElement( name );
	if( child.hasAttribute( "value" ) )
	{
		child.setAttribute( "value", value );
	}
	else
	{
		e.setAttribute( name, value );
	}
}

QJsonObject takeNumbers( QDomElement e )
{
	QJsonObject out;
	QStringList names;
	const QDomNamedNodeMap attributes = e.attributes();
	for( int i = 0; i < attributes.count(); ++i ) { names << attributes.item( i ).nodeName(); }
	for( const QDomElement & child : children( e ) )
	{
		if( child.hasAttribute( "value" ) && child.hasAttribute( "scale_type" ) ) { names << child.tagName(); }
	}
	for( const QString & name : names )
	{
		const QDomElement child = e.firstChildElement( name );
		const QString text = child.hasAttribute( "value" ) ? child.attribute( "value" ) : e.attribute( name );
		bool ok = false;
		const double value = text.toDouble( &ok );
		if( ok && qIsFinite( value ) && text.size() < 24 && numberText( value ).toFloat() == float( value ) )
		{
			out[name] = value;
			takeValue( e, name );
		}
	}
	return out;
}

void putNumbers( QDomElement e, const QJsonObject & values, const QString & what )
{
	QSet<QString> open;
	const QDomNamedNodeMap attributes = e.attributes();
	for( int i = 0; i < attributes.count(); ++i )
	{
		if( attributes.item( i ).nodeValue() == Hole ) { open << attributes.item( i ).nodeName(); }
	}
	for( const QDomElement & child : children( e ) )
	{
		if( child.attribute( "value" ) == Hole ) { open << child.tagName(); }
	}
	for( auto it = values.begin(); it != values.end(); ++it )
	{
		if( !open.contains( it.key() ) || !it.value().isDouble() )
		{
			QStringList known = open.values();
			known.sort();
			fail( what + ( open.contains( it.key() ) ? ": \"" + it.key() + "\" must be a number" :
				": there is no \"" + it.key() + "\"; there is " + known.join( ", " ) ) );
		}
		putValue( e, it.key(), valueText( it.value() ) );
		open.remove( it.key() );
	}
	if( !open.isEmpty() )
	{
		fail( what + ": \"" + *open.begin() + "\" is missing" );
	}
}

// knobs of the only plugin inside a Carla rack; empty when there is none or several
QList<QPair<QString, QDomElement>> carlaKnobs( const QDomElement & instrument )
{
	QList<QPair<QString, QDomElement>> out;
	const QDomElement carla = instrument.firstChildElement().firstChildElement( "CARLA-PROJECT" );
	const QList<QDomElement> plugins = children( carla, "Plugin" );
	if( plugins.size() != 1 )
	{
		return out;
	}
	static const QStringList played = { "freq", "gain", "gate", "polyphony" };
	QSet<QString> seen;
	for( const QDomElement & p : children( plugins[0].firstChildElement( "Data" ), "Parameter" ) )
	{
		const QString name = p.firstChildElement( "Name" ).text();
		if( played.contains( p.firstChildElement( "Symbol" ).text() ) || seen.contains( name ) || p.firstChildElement( "Value" ).isNull() ) { continue; }
		seen << name;
		out << qMakePair( name, p.firstChildElement( "Value" ) );
	}
	return out;
}

QString carlaPlugin( const QDomElement & instrument )
{
	const QDomElement info = instrument.firstChildElement().firstChildElement( "CARLA-PROJECT" ).firstChildElement( "Plugin" ).firstChildElement( "Info" );
	for( const char * tag : { "URI", "Label", "Filename", "Binary" } )
	{
		if( !info.firstChildElement( tag ).text().isEmpty() ) { return info.firstChildElement( tag ).text().section( '/', -1 ); }
	}
	return QString();
}

void setText( QDomElement e, const QString & text )
{
	while( e.hasChildNodes() ) { e.removeChild( e.firstChild() ); }
	e.appendChild( e.ownerDocument().createTextNode( text ) );
}

QString effectName( const QDomElement & effect )
{
	for( const QDomElement & a : children( effect.firstChildElement( "key" ), "attribute" ) )
	{
		if( a.attribute( "name" ) == "plugin" ) { return effect.attribute( "name" ) + "/" + a.attribute( "value" ); }
	}
	return effect.attribute( "name" );
}

QDomElement effectControls( const QDomElement & effect )
{
	for( const QDomElement & e : children( effect ) )
	{
		if( e.tagName() != "key" && e.tagName() != "connection" && !e.hasAttribute( "scale_type" ) ) { return e; }
	}
	return QDomElement();
}

QJsonArray takeEffects( const QDomElement & chain )
{
	QJsonArray out;
	for( QDomElement effect : children( chain, "effect" ) )
	{
		QJsonObject one;
		one["name"] = effectName( effect );
		if( holds( effect, "on" ) ) { one["on"] = takeValue( effect, "on" ).toInt() != 0; }
		if( holds( effect, "wet" ) ) { one["wet"] = numberOrText( takeValue( effect, "wet" ) ); }
		QDomElement controls = effectControls( effect );
		QJsonObject knobs;
		if( !controls.isNull() )
		{
			knobs = takeNumbers( controls );
			for( QDomElement port : children( controls ) )	// LADSPA keeps them one level deeper
			{
				if( port.hasAttribute( "data" ) || port.firstChildElement( "data" ).hasAttribute( "value" ) )
				{
					knobs[port.tagName()] = numberOrText( takeValue( port, "data" ) );
				}
			}
		}
		one["knobs"] = knobs;
		out << one;
	}
	return out;
}

// what the JSON leaves out of something new keeps the value LMMS gives it
QJsonObject over( QJsonObject values, const QJsonObject & given )
{
	for( auto it = given.begin(); it != given.end(); ++it ) { values[it.key()] = it.value(); }
	return values;
}

// the effects of the chain as the JSON wants them: kept, sorted, removed or new
QList<QDomElement> arrangeEffects( QDomElement chain, QJsonArray & wanted )
{
	QList<QDomElement> effects = children( chain, "effect" ), out;
	bool same = effects.size() == wanted.size();
	for( int i = 0; same && i < effects.size(); ++i ) { same = effectName( effects[i] ) == wanted[i].toObject()["name"].toString(); }
	if( same ) { return effects; }
	for( QDomElement effect : effects ) { chain.removeChild( effect ); }
	for( int i = 0; i < wanted.size(); ++i )
	{
		QJsonObject one = wanted[i].toObject();
		const QString name = one["name"].toString();
		QDomElement effect;
		for( int j = 0; effect.isNull() && j < effects.size(); ++j ) { if( effectName( effects[j] ) == name ) { effect = effects.takeAt( j ); } }
		if( effect.isNull() )
		{
			QDomDocument doc = chain.ownerDocument();
			QString error;
			effect = PluginCatalog::effect( doc, name, error );
			if( effect.isNull() ) { fail( error ); }
			QDomElement scratch = doc.createElement( "fxchain" );
			scratch.appendChild( effect );
			const QJsonObject usual = takeEffects( scratch )[0].toObject();
			const QJsonObject knobs = over( usual["knobs"].toObject(), one["knobs"].toObject() );
			one = over( usual, one );
			one["knobs"] = knobs;
			wanted[i] = one;
		}
		chain.appendChild( effect );
		out << effect;
	}
	chain.setAttribute( "numofeffects", out.size() );
	if( chain.firstChildElement( "enabled" ).isNull() ) { chain.setAttribute( "enabled", out.isEmpty() ? 0 : 1 ); }
	return out;
}

void putEffects( const QDomElement & chain, const QJsonValue & value )
{
	QJsonArray wanted = value.toArray();
	const QList<QDomElement> effects = arrangeEffects( chain, wanted );
	for( int i = 0; i < effects.size(); ++i )
	{
		const QJsonObject one = wanted[i].toObject();
		const QString name = one["name"].toString();
		allowKeys( one, { "name", "on", "wet", "knobs" } );
		if( holds( effects[i], "on" ) ) { putValue( effects[i], "on", one["on"].toBool() ? "1" : "0" ); }
		if( holds( effects[i], "wet" ) )
		{
			if( !one["wet"].isDouble() ) { fail( name + ": \"wet\" must be a number" ); }
			putValue( effects[i], "wet", valueText( one["wet"] ) );
		}
		QJsonObject knobs = one["knobs"].toObject();
		QDomElement controls = effectControls( effects[i] );
		for( QDomElement port : children( controls ) )
		{
			if( port.hasAttribute( "data" ) || port.firstChildElement( "data" ).hasAttribute( "value" ) )
			{
				if( !knobs.contains( port.tagName() ) ) { fail( name + ": \"" + port.tagName() + "\" is missing" ); }
				putValue( port, "data", valueText( knobs.take( port.tagName() ) ) );
			}
		}
		if( !controls.isNull() ) { putNumbers( controls, knobs, name ); }
	}
}


// ---- one track

QString slug( const QString & name )
{
	QString out;
	for( const QChar c : name.normalized( QString::NormalizationForm_D ).toLower() )
	{
		out += c.unicode() < 128 && c.isLetterOrNumber() ? QString( c ) : c.category() == QChar::Mark_NonSpacing ? QString() : QString( "-" );
	}
	out.replace( QRegularExpression( "-+" ), "-" ).remove( QRegularExpression( "^-|-$" ) );
	return out.isEmpty() ? QString( "track" ) : out.left( 60 );
}

QString internalFile( const QString & file )
{
	return "internal/" + file.left( file.size() - 5 ) + ".xml";
}

QByteArray xmlText( const QDomElement & element )
{
	QDomDocument doc;
	doc.appendChild( doc.importNode( element, true ) );
	return doc.toByteArray( 1 );
}

QDomElement xmlOf( QDomDocument & doc, const ModularProject::Parts & parts, const QString & file )
{
	if( !parts.contains( file ) )
	{
		fail( file + ": the file is missing" );
	}
	QDomDocument inner;
	QString message;
	int line = 0;
	if( !inner.setContent( parts[file], &message, &line ) )
	{
		fail( QString( "%1:%2: %3" ).arg( file ).arg( line ).arg( message ) );
	}
	return doc.importNode( inner.documentElement(), true ).toElement();
}

const char * const TrackTypes[] = { "instrument", "beat", "sample", "event", "video", "automation", "hidden" };

bool isBeatRow( const QDomElement & pattern, int barTicks, int beatCount )
{
	const int pos = pattern.attribute( "pos" ).toInt();
	return pattern.tagName() == "pattern" && pos % barTicks == 0 && pos / barTicks < beatCount;
}

struct TrackJson
{
	QJsonObject json;
	QDomElement shell;
} ;

// inBeats: an instrument of the beat editor, whose patterns belong to beats.json
// or one whose position is no beat, which stays in the XML
TrackJson trackJson( const QDomElement & track, int barTicks, bool inBeats, int beatCount )
{
	TrackJson out;
	out.shell = track.cloneNode( true ).toElement();
	const int type = track.attribute( "type" ).toInt();
	out.json["name"] = track.attribute( "name" );
	out.shell.setAttribute( "name", Hole );
	out.json["type"] = QString( TrackTypes[qBound( 0, type, 6 )] );
	if( holds( out.shell, "muted" ) ) { out.json["muted"] = takeValue( out.shell, "muted" ).toInt() != 0; }
	if( type == 0 )
	{
		QDomElement box = out.shell.firstChildElement( "instrumenttrack" );
		out.json["volume"] = numberOrText( takeValue( box, "vol" ) );
		out.json["pan"] = numberOrText( takeValue( box, "pan" ) );
		if( holds( box, "fxch" ) ) { out.json["channel"] = numberOrText( takeValue( box, "fxch" ) ); }
		const QDomElement instrument = box.firstChildElement( "instrument" );
		out.json["instrument"] = instrument.attribute( "name" );
		QJsonObject knobs;
		const auto carla = carlaKnobs( instrument );
		if( !carla.isEmpty() )
		{
			out.json["plugin"] = carlaPlugin( instrument );
			for( const auto & knob : carla )
			{
				knobs[knob.first] = numberOrText( knob.second.text() );
				setText( knob.second, Hole );
			}
		}
		else if( !instrument.firstChildElement().isNull() )
		{
			knobs = takeNumbers( instrument.firstChildElement() );
		}
		if( instrument.firstChildElement().hasAttribute( "src" ) )
		{
			out.json["file"] = instrument.firstChildElement().attribute( "src" );
			instrument.firstChildElement().setAttribute( "src", Hole );
		}
		out.json["knobs"] = knobs;
		out.json["effects"] = takeEffects( box.firstChildElement( "fxchain" ) );
	}
	QJsonArray blocks;
	const QString tag = type == 0 ? "pattern" : type == 5 ? "automationpattern" : "";
	for( const QDomElement & block : tag.isEmpty() ? QList<QDomElement>() : children( out.shell, tag ) )
	{
		if( inBeats && !isBeatRow( block, barTicks, beatCount ) ) { continue; }
		if( !inBeats ) { blocks << ( type == 0 ? patternJson( block, barTicks ) : automationJson( block, barTicks ) ); }
		out.shell.removeChild( block );
	}
	if( !inBeats && !tag.isEmpty() ) { out.json["blocks"] = blocks; }
	return out;
}

// the instrument as LMMS creates it, with its values in usual and holes in their place
QDomElement freshInstrument( QDomDocument & doc, const QString & name, const QString & plugin, QJsonObject & usual )
{
	QString error;
	const QDomElement track = PluginCatalog::track( doc, name, plugin, error );
	if( track.isNull() ) { fail( error ); }
	const TrackJson fresh = trackJson( track, 192, false, 0 );
	usual = fresh.json;
	return fresh.shell.firstChildElement( "instrumenttrack" ).firstChildElement( "instrument" );
}

// puts the instrument the JSON asks for; the knobs it leaves out get their usual value
QJsonObject putInstrument( QDomDocument & doc, QDomElement box, const QJsonObject & json )
{
	QDomElement instrument = box.firstChildElement( "instrument" );
	const QString name = json["instrument"].toString(), plugin = json["plugin"].toString();
	QJsonObject knobs = json["knobs"].toObject(), usual;
	QString file = json["file"].toString();
	if( name != instrument.attribute( "name" ) || ( json.contains( "plugin" ) && plugin != carlaPlugin( instrument ) ) )
	{
		const QDomElement fresh = freshInstrument( doc, name, plugin, usual );
		box.replaceChild( fresh, instrument );
		instrument = fresh;
		knobs = over( usual["knobs"].toObject(), knobs );
		if( !json.contains( "file" ) ) { file = usual["file"].toString(); }
	}
	QDomElement inner = instrument.firstChildElement();
	if( inner.attribute( "src" ) == Hole ) { inner.setAttribute( "src", file ); }
	else if( json.contains( "file" ) ) { fail( "\"file\" is only for instruments that play one" ); }

	auto carla = carlaKnobs( instrument );
	if( carla.isEmpty() )
	{
		if( !inner.isNull() ) { putNumbers( inner, knobs, "knobs" ); }
		return knobs;
	}
	QStringList before, now;
	for( const auto & knob : carla ) { before << knob.first; }
	before.sort();
	if( before != knobs.keys() && PluginCatalog::needsRefit( instrument ) )
	{
		// it was rebuilt with other knobs since the song was saved
		PluginCatalog::refit( instrument );
		carla = carlaKnobs( instrument );
	}
	for( const auto & knob : carla )
	{
		now << knob.first;
		if( !knobs.contains( knob.first ) && knob.second.text() != Hole ) { continue; }
		if( !knobs[knob.first].isDouble() ) { fail( "the knob \"" + knob.first + "\" must be a number" ); }
		setText( knob.second, valueText( knobs[knob.first] ) );
	}
	for( const QString & knob : knobs.keys() )
	{
		if( !now.contains( knob ) && !before.contains( knob ) ) { fail( "there is no knob \"" + knob + "\"; there is " + now.join( ", " ) ); }
	}
	return knobs;
}

QDomElement trackXml( QDomDocument & doc, const QJsonObject & json, const QDomElement & shell, int barTicks, bool inBeats )
{
	QDomElement out = shell;
	const int type = out.attribute( "type" ).toInt();
	if( out.attribute( "name" ) != Hole )
	{
		return out;			// kept whole as XML
	}
	QStringList allowed = { "name", "type", "muted" };
	if( type == 0 ) { allowed << "instrument" << "plugin" << "file" << "volume" << "pan" << "channel" << "knobs" << "effects"; }
	if( ( type == 0 && !inBeats ) || type == 5 ) { allowed << "blocks"; }
	allowKeys( json, allowed );
	if( json["name"].toString().isEmpty() ) { fail( "\"name\" is missing" ); }
	out.setAttribute( "name", json["name"].toString() );
	if( holds( out, "muted" ) ) { putValue( out, "muted", json["muted"].toBool() ? "1" : "0" ); }
	if( type == 0 )
	{
		QDomElement box = out.firstChildElement( "instrumenttrack" );
		const QPair<const char *, const char *> values[] = { { "volume", "vol" }, { "pan", "pan" }, { "channel", "fxch" } };
		for( const auto & value : values )
		{
			if( !holds( box, value.second ) ) { continue; }
			if( !json[value.first].isDouble() ) { fail( QString( "\"%1\" must be a number" ).arg( value.first ) ); }
			putValue( box, value.second, valueText( json[value.first] ) );
		}
		putInstrument( doc, box, json );
		putEffects( box.firstChildElement( "fxchain" ), json["effects"] );
	}
	QSet<int> places;
	for( const QJsonValue & value : json["blocks"].toArray() )
	{
		const QJsonObject block = value.toObject();
		const QString where = QString( "block \"%1\" at bar %2: " ).arg( block["name"].toString() ).arg( block["bar"].toInt() );
		try
		{
			out.appendChild( type == 0 ? patternXml( doc, block, barTicks ) : automationXml( doc, block, barTicks ) );
		}
		catch( const Problem & problem ) { fail( where + problem.text ); }
	}
	return out;
}


// ---- beats

// [1, "4-7", {"bar": 9, "bars": 2}]: the bars where a beat plays
QJsonArray placesJson( const QDomElement & track, int barTicks )
{
	QList<QDomElement> blocks = children( track, "bbtco" );
	std::stable_sort( blocks.begin(), blocks.end(), []( const QDomElement & a, const QDomElement & b ) {
		return a.attribute( "pos" ).toInt() < b.attribute( "pos" ).toInt(); } );
	QJsonArray out;
	int first = 0, last = 0;
	const auto close = [&]() {
		if( first ) { out << ( first == last ? QJsonValue( first ) : QJsonValue( QString( "%1-%2" ).arg( first ).arg( last ) ) ); }
		first = last = 0;
	};
	for( const QDomElement & block : blocks )
	{
		const int pos = block.attribute( "pos" ).toInt(), length = block.attribute( "len" ).toInt();
		const int bar = pos / barTicks + 1;
		if( pos % barTicks == 0 && length == barTicks && block.attribute( "name" ).isEmpty() && !block.attribute( "muted" ).toInt() &&
			block.attribute( "usestyle" ) == "1" )
		{
			if( first && bar == last + 1 ) { last = bar; continue; }
			close();
			first = last = bar;
			continue;
		}
		close();
		QJsonObject one;
		putPosition( one, pos, barTicks );
		one["length"] = stepsOf( length );
		if( !block.attribute( "name" ).isEmpty() ) { one["name"] = block.attribute( "name" ); }
		if( block.attribute( "muted" ).toInt() ) { one["muted"] = true; }
		if( block.attribute( "usestyle" ) != "1" ) { one["color"] = block.attribute( "color" ); }
		out << one;
	}
	close();
	return out;
}

QDomElement placeXml( QDomDocument & doc, int pos, int length, const QJsonObject & one )
{
	QDomElement out = doc.createElement( "bbtco" );
	out.setAttribute( "name", one["name"].toString() );
	out.setAttribute( "pos", pos );
	out.setAttribute( "len", length );
	out.setAttribute( "muted", one["muted"].toBool() ? 1 : 0 );
	out.setAttribute( "color", one["color"].toString( "4286759599" ) );
	out.setAttribute( "usestyle", one.contains( "color" ) ? 0 : 1 );
	return out;
}

void putPlaces( QDomDocument & doc, QDomElement track, const QJsonArray & places, int barTicks )
{
	for( const QJsonValue & place : places )
	{
		if( place.isObject() )
		{
			const QJsonObject one = place.toObject();
			allowKeys( one, { "bar", "at", "length", "name", "muted", "color" } );
			track.appendChild( placeXml( doc, positionOf( one, barTicks ), ticksOf( one["length"] ), one ) );
			continue;
		}
		static const QRegularExpression range( "^(\\d+)-(\\d+)$" );
		const QRegularExpressionMatch match = range.match( place.toString() );
		const int first = match.hasMatch() ? match.captured( 1 ).toInt() : place.toInt();
		const int last = match.hasMatch() ? match.captured( 2 ).toInt() : first;
		if( first < 1 || last < first || last > 100000 )
		{
			fail( "\"bars\" lists bars like 3 or \"5-8\", not " + compact( place ) );
		}
		for( int bar = first; bar <= last; ++bar ) { track.appendChild( placeXml( doc, ( bar - 1 ) * barTicks, barTicks, QJsonObject() ) ); }
	}
}

QString grouped( const QString & steps )
{
	QStringList groups;
	for( int i = 0; i < steps.size(); i += 4 ) { groups << steps.mid( i, 4 ); }
	return groups.join( ' ' );
}

QMap<int, QChar> hitLetters( const QList<QDomElement> & drums )
{
	QMap<int, int> uses;
	for( const QDomElement & drum : drums )
	{
		for( const QDomElement & pattern : children( drum, "pattern" ) )
		{
			for( const QDomElement & note : children( pattern, "note" ) )
			{
				if( plainHit( note ) ) { ++uses[note.attribute( "vol" ).toInt()]; }
			}
		}
	}
	QList<int> volumes = uses.keys();
	std::stable_sort( volumes.begin(), volumes.end(), [&]( int a, int b ) { return ( a == 100 ) != ( b == 100 ) ? a == 100 : uses[a] > uses[b]; } );
	QMap<int, QChar> letters;
	for( int i = 0; i < volumes.size() && i < HitChars.size(); ++i ) { letters[volumes[i]] = HitChars[i]; }
	return letters;
}

// a row is "x... .... x.x. ...." or, with notes that do not fit there, an object
QJsonValue rowJson( const QDomElement & pattern, const QString & trackName, const QMap<int, QChar> & letters )
{
	const int size = pattern.attribute( "steps" ).toInt();
	QString steps( qMax( 1, size ), '.' );
	QDomElement rest = pattern.cloneNode( false ).toElement();
	for( const QDomElement & note : children( pattern, "note" ) )
	{
		const int step = note.attribute( "pos" ).toInt() / Step;
		const QChar letter = letters.value( note.attribute( "vol" ).toInt(), '.' );
		if( plainHit( note ) && step < steps.size() && steps[step] == '.' && letter != '.' )
		{
			steps[step] = letter;
		}
		else
		{
			rest.appendChild( note.cloneNode( true ) );
		}
	}
	const QJsonArray notes = notesJson( rest );
	const bool melodic = pattern.attribute( "type" ) != "0", muted = pattern.attribute( "muted" ).toInt();
	const bool named = pattern.attribute( "name" ) != trackName;
	if( notes.isEmpty() && !melodic && !muted && !named )
	{
		return grouped( steps );
	}
	QJsonObject out;
	out["steps"] = grouped( steps );
	if( !notes.isEmpty() ) { out["notes"] = notes; }
	if( melodic ) { out["type"] = "notes"; }
	if( muted ) { out["muted"] = true; }
	if( named ) { out["name"] = pattern.attribute( "name" ); }
	return out;
}

QDomElement rowXml( QDomDocument & doc, const QJsonValue & value, const QMap<QChar, int> & volumes, const QString & name, int index, int barTicks )
{
	const QJsonObject row = value.toObject();
	allowKeys( row, { "steps", "notes", "type", "muted", "name" } );
	QString steps = value.isString() ? value.toString() : row["steps"].toString();
	steps.remove( ' ' );
	if( value.isUndefined() ) { steps = QString( StepsPerBeatRow, '.' ); }
	if( steps.isEmpty() ) { fail( name + ": the steps are missing" ); }
	QDomElement out = doc.createElement( "pattern" );
	out.setAttribute( "type", row["type"].toString() == "notes" ? 1 : 0 );
	out.setAttribute( "name", row.contains( "name" ) ? row["name"].toString() : name );
	out.setAttribute( "pos", index * barTicks );
	out.setAttribute( "muted", row["muted"].toBool() ? 1 : 0 );
	out.setAttribute( "steps", steps.size() );
	for( int i = 0; i < steps.size(); ++i )
	{
		if( steps[i] == '.' ) { continue; }
		if( !volumes.contains( steps[i] ) ) { fail( name + ": \"" + steps[i] + "\" is not in \"hits\"" ); }
		QDomElement note = doc.createElement( "note" );
		note.setAttribute( "pos", i * Step );
		note.setAttribute( "key", 57 );
		note.setAttribute( "len", -192 );
		note.setAttribute( "vol", volumes[steps[i]] );
		note.setAttribute( "pan", 0 );
		out.appendChild( note );
	}
	for( const QJsonValue & note : row["notes"].toArray() ) { out.appendChild( noteXml( doc, note ) ); }
	return out;
}

// bookkeeping of a running LMMS that it never stores
void dropMarks( QDomElement e )
{
	for( QDomElement child : children( e ) )
	{
		if( child.hasAttribute( "metadata" ) ) { e.removeChild( child ); }
		else { dropMarks( child ); }
	}
}

QDomElement beatRack( const QDomElement & container )
{
	for( const QDomElement & track : children( container, "track" ) )
	{
		const QDomElement rack = track.firstChildElement( "bbtrack" ).firstChildElement( "trackcontainer" );
		if( !rack.isNull() ) { return rack; }
	}
	return QDomElement();
}

int barTicksOf( const QDomElement & head )
{
	const int numerator = head.attribute( "timesig_numerator", "4" ).toInt(), denominator = head.attribute( "timesig_denominator", "4" ).toInt();
	return numerator > 0 && denominator > 0 ? 192 * numerator / denominator : 192;
}


// ---- comparing

bool sameText( const QString & a, const QString & b )
{
	bool okA = false, okB = false;
	const double x = a.toDouble( &okA ), y = b.toDouble( &okB );
	return a == b || ( okA && okB && qAbs( x - y ) <= 1e-6 * qMax( 1.0, qMax( qAbs( x ), qAbs( y ) ) ) );
}

QString ownText( const QDomElement & e )
{
	QString out;
	for( QDomNode n = e.firstChild(); !n.isNull(); n = n.nextSibling() )
	{
		if( n.isText() || n.isCDATASection() ) { out += n.nodeValue(); }
	}
	return out.trimmed();
}

// notes and blocks may be stored in any order without changing the song
QList<QDomElement> sortedChildren( const QDomElement & e )
{
	QList<QDomElement> out = children( e );
	const auto rank = []( const QDomElement & c ) {
		const bool loose = c.tagName() == "note" || c.tagName() == "pattern" || c.tagName() == "bbtco" || c.tagName() == "automationpattern";
		return loose ? qMakePair( c.attribute( "pos" ).toLongLong() * 1000 + c.attribute( "key" ).toInt() + 1,
			c.attribute( "len" ).toInt() * 1000 + c.attribute( "vol" ).toInt() ) : qMakePair( 0ll, 0 );
	};
	std::stable_sort( out.begin(), out.end(), [&]( const QDomElement & a, const QDomElement & b ) { return rank( a ) < rank( b ); } );
	return out;
}

bool isDefault( const QDomElement & e, const QString & attribute )
{
	// LMMS 1.2.2 neither reads these nor needs them
	return ( e.tagName() == "pattern" && attribute == "len" ) || attribute == "metadata" ||
		( e.tagName() == "bbtco" && attribute == "color" && e.attribute( "usestyle" ) == "1" );
}

}	// namespace


QString ModularProject::difference( const QDomElement & a, const QDomElement & b, const QString & where )
{
	const QString here = where + "/" + a.tagName() + ( a.hasAttribute( "name" ) ? "[" + a.attribute( "name" ) + "]" : QString() );
	if( a.tagName() != b.tagName() )
	{
		return here + ": <" + a.tagName() + "> and <" + b.tagName() + ">";
	}
	QSet<QString> names;
	for( const QDomElement & e : { a, b } )
	{
		for( int i = 0; i < e.attributes().count(); ++i ) { names << e.attributes().item( i ).nodeName(); }
	}
	for( const QString & name : names )
	{
		if( isDefault( a, name ) ) { continue; }
		if( a.hasAttribute( name ) != b.hasAttribute( name ) || !sameText( a.attribute( name ), b.attribute( name ) ) )
		{
			return QString( "%1: %2 is \"%3\" and \"%4\"" ).arg( here, name, a.attribute( name ).left( 40 ), b.attribute( name ).left( 40 ) );
		}
	}
	if( !sameText( ownText( a ), ownText( b ) ) )
	{
		return QString( "%1: \"%2\" and \"%3\"" ).arg( here, ownText( a ).left( 40 ), ownText( b ).left( 40 ) );
	}
	const QList<QDomElement> x = sortedChildren( a ), y = sortedChildren( b );
	for( int i = 0; i < qMin( x.size(), y.size() ); ++i )
	{
		const QString found = difference( x[i], y[i], here );
		if( !found.isEmpty() ) { return found; }
	}
	return x.size() == y.size() ? QString() : QString( "%1: %2 and %3 elements" ).arg( here ).arg( x.size() ).arg( y.size() );
}


bool ModularProject::isIndex( const QDomDocument & doc )
{
	return doc.documentElement().hasAttribute( "parts" );
}


QString ModularProject::partsDir( const QString & projectFile, const QDomDocument & index )
{
	return QFileInfo( projectFile ).absoluteDir().filePath( index.documentElement().attribute( "parts" ) );
}


QString ModularProject::defaultPartsDir( const QString & projectFile )
{
	return QFileInfo( projectFile ).completeBaseName() + ".parts";
}


QByteArray ModularProject::indexFor( const QString & projectFile )
{
	QDomDocument doc( "lmms-project" );
	doc.appendChild( doc.createProcessingInstruction( "xml", "version=\"1.0\"" ) );
	QDomElement root = doc.createElement( "lmms-project" );
	root.setAttribute( "version", "1.0" );
	root.setAttribute( "type", "song" );
	root.setAttribute( "creator", "LMMS-IA" );
	root.setAttribute( "format", FormatVersion );
	root.setAttribute( "parts", defaultPartsDir( projectFile ) );
	doc.appendChild( root );
	return doc.toByteArray( 2 );
}


ModularProject::Parts ModularProject::split( const QDomDocument & project, const Names & known )
{
	Parts parts;
	QDomDocument doc = project.cloneNode( true ).toDocument();
	dropMarks( doc.documentElement() );
	const QDomDocument original = doc.cloneNode( true ).toDocument();
	QDomElement root = doc.documentElement(), head = root.firstChildElement( "head" ), song = root.firstChildElement( "song" );
	const int barTicks = barTicksOf( head );
	QDomElement container = song.firstChildElement( "trackcontainer" );

	int beatCount = 0;
	for( const QDomElement & track : children( container, "track" ) ) { beatCount += track.attribute( "type" ) == "1"; }

	QStringList used;
	const auto fileFor = [&]( const QString & folder, const QString & name, const QStringList & names, int index ) {
		QString file = names.value( index );
		for( int i = 1; file.isEmpty() || used.contains( file ); ++i )
		{
			file = folder + "/" + slug( name ) + ( i > 1 ? "-" + QString::number( i ) : QString() ) + ".json";
			if( names.contains( file ) ) { file.clear(); }
		}
		used << file;
		return file;
	};
	const auto store = [&]( const QString & file, const QDomElement & track, bool inBeats ) {
		TrackJson one = trackJson( track, barTicks, inBeats, beatCount );
		QDomElement expected = track.cloneNode( true ).toElement();
		if( inBeats )
		{
			for( const QDomElement & p : children( expected, "pattern" ) ) { if( isBeatRow( p, barTicks, beatCount ) ) { expected.removeChild( p ); } }
		}
		QString lost;
		try
		{
			QDomDocument scratch;
			const QJsonObject json = QJsonDocument::fromJson( fileJson( one.json ) ).object();
			lost = difference( expected, trackXml( scratch, json, scratch.importNode( one.shell, true ).toElement(), barTicks, inBeats ) );
		}
		catch( const Problem & problem ) { lost = problem.text; }
		if( !lost.isEmpty() )
		{
			one.shell = expected;
			one.json = QJsonObject();
			one.json["name"] = track.attribute( "name" );
			one.json["note"] = "Kept as LMMS wrote it, in " + internalFile( file ) + ". Edit it in LMMS.";
		}
		parts[file] = fileJson( one.json );
		parts[internalFile( file )] = xmlText( one.shell );
	};

	// the instruments of the beat editor and the beats
	QJsonArray trackFiles, drumFiles, beats;
	const QDomElement rack = beatRack( container );
	const QList<QDomElement> drums = children( rack, "track" );
	const QMap<int, QChar> letters = hitLetters( drums );
	QStringList drumNames;
	for( int i = 0; i < drums.size(); ++i )
	{
		const QString file = fileFor( "drums", drums[i].attribute( "name" ), known.drums, i );
		store( file, drums[i], true );
		drumFiles << file;
		drumNames << QFileInfo( file ).completeBaseName();
	}
	QStringList melodic;
	int beatIndex = 0, trackIndex = 0;
	for( QDomElement track : children( container, "track" ) )
	{
		if( track.attribute( "type" ) != "1" )
		{
			const QString file = fileFor( "tracks", track.attribute( "name" ), known.tracks, trackIndex++ );
			store( file, track, false );
			trackFiles << file;
			continue;
		}
		QJsonObject beat;
		beat["name"] = track.attribute( "name" );
		beat["bars"] = placesJson( track, barTicks );
		if( track.attribute( "muted" ).toInt() ) { beat["muted"] = true; }
		QJsonObject rows;
		for( int i = 0; i < drums.size(); ++i )
		{
			if( drums[i].attribute( "type" ) != "0" ) { continue; }
			bool found = false;
			for( const QDomElement & pattern : children( drums[i], "pattern" ) )
			{
				if( pattern.attribute( "pos" ).toInt() != beatIndex * barTicks ) { continue; }
				found = true;
				const QJsonValue row = rowJson( pattern, drums[i].attribute( "name" ), letters );
				if( !row.isString() || row.toString().contains( QRegularExpression( "[^. ]" ) ) || row.toString().size() != 19 ) { rows[drumNames[i]] = row; }
			}
			if( !found ) { rows[drumNames[i]] = QJsonValue::Null; }		// this drum has no pattern here
		}
		beat["steps"] = rows;
		beats << beat;
		trackFiles << QString( "beat:%1" ).arg( beatIndex++ );
	}

	QJsonObject beatsJson, hits;
	for( auto it = letters.begin(); it != letters.end(); ++it ) { hits[QString( it.value() )] = it.key(); }
	beatsJson["hits"] = hits;
	beatsJson["beats"] = beats;

	// what is left of the project, with holes for tempo and mixer
	QJsonObject songJson;
	songJson["format"] = FormatVersion;
	songJson["tempo"] = numberOrText( takeValue( head, "bpm" ) );
	songJson["volume"] = numberOrText( takeValue( head, "mastervol" ) );
	songJson["transpose"] = numberOrText( takeValue( head, "masterpitch" ) );
	songJson["tracks"] = trackFiles;
	songJson["drums"] = drumFiles;
	QJsonArray channels;
	for( QDomElement channel : children( song.firstChildElement( "fxmixer" ), "fxchannel" ) )
	{
		QJsonObject one;
		one["name"] = channel.attribute( "name" );
		one["number"] = numberOrText( channel.attribute( "num" ) );
		channel.setAttribute( "name", Hole );
		if( holds( channel, "volume" ) ) { one["volume"] = numberOrText( takeValue( channel, "volume" ) ); }
		if( holds( channel, "muted" ) ) { one["muted"] = takeValue( channel, "muted" ).toInt() != 0; }
		one["effects"] = takeEffects( channel.firstChildElement( "fxchain" ) );
		channels << one;
	}
	QJsonObject mixer;
	mixer["channels"] = channels;

	QDomElement rackShell;
	if( !rack.isNull() )
	{
		rackShell = rack.cloneNode( false ).toElement();
	}
	for( QDomElement track : children( container, "track" ) )
	{
		if( track.attribute( "type" ) != "1" ) { container.removeChild( track ); continue; }
		// a beat keeps its place among the tracks and whatever the JSON does not show
		for( const QDomElement & place : children( track, "bbtco" ) ) { track.removeChild( place ); }
		QDomElement box = track.firstChildElement( "bbtrack" );
		const QDomElement inner = box.firstChildElement( "trackcontainer" );
		if( !inner.isNull() ) { box.replaceChild( rackShell, inner ); }
		track.setAttribute( "name", Hole );
		if( holds( track, "muted" ) ) { takeValue( track, "muted" ); }
	}
	parts["song.json"] = fileJson( songJson );
	parts["mixer.json"] = fileJson( mixer );
	parts["beats.json"] = fileJson( beatsJson );
	parts["internal/song.xml"] = xmlText( root );

	QStringList errors;
	const QDomDocument back = join( parts, errors );
	const QString lost = errors.isEmpty() ? difference( original.documentElement(), back.documentElement() ) : errors.join( "\n" );
	if( !lost.isEmpty() )
	{
		// never save less than there was: the caller reports it and nothing is written
		parts.clear();
		parts["error"] = lost.toUtf8();
	}
	return parts;
}


QDomDocument ModularProject::join( const Parts & parts, QStringList & errors )
{
	QDomDocument doc( "lmms-project" );
	QString file = "song.json";
	const auto guarded = [&]( const QString & name, const std::function<void()> & work ) {
		file = name;
		try { work(); }
		catch( const Problem & problem )
		{
			errors << ( problem.text.startsWith( file + ":" ) || problem.text.startsWith( "internal/" ) ? problem.text : file + ": " + problem.text );
		}
	};
	doc.appendChild( doc.createProcessingInstruction( "xml", "version=\"1.0\"" ) );
	QJsonObject songJson, mixer, beatsJson;
	QDomElement root;
	guarded( "song.json", [&]() {
		songJson = parsed( parts, file );
		allowKeys( songJson, { "format", "tempo", "volume", "transpose", "tracks", "drums" } );
		if( songJson["format"].toInt() < 1 || songJson["format"].toInt() > FormatVersion ) { fail( QString( "format %1 is not supported by this version" ).arg( songJson["format"].toInt() ) ); }
		between( songJson["tempo"], 10, 999, "tempo" );
		between( songJson["volume"], 0, 200, "volume" );
		between( songJson["transpose"], -12, 12, "transpose" );
		root = xmlOf( doc, parts, "internal/song.xml" );
	} );
	if( root.isNull() ) { return doc; }
	doc.appendChild( root );
	QDomElement head = root.firstChildElement( "head" ), song = root.firstChildElement( "song" );
	putValue( head, "bpm", valueText( songJson["tempo"] ) );
	putValue( head, "mastervol", valueText( songJson["volume"] ) );
	putValue( head, "masterpitch", valueText( songJson["transpose"] ) );
	const int barTicks = barTicksOf( head );

	guarded( "mixer.json", [&]() {
		mixer = parsed( parts, file );
		allowKeys( mixer, { "channels" } );
		QList<QDomElement> channels = children( song.firstChildElement( "fxmixer" ), "fxchannel" );
		QJsonArray wanted = mixer["channels"].toArray();
		if( wanted.size() < channels.size() ) { fail( "channels are removed in LMMS; a new one goes at the end" ); }
		for( int i = channels.size(); i < wanted.size(); ++i )
		{
			QDomElement added = doc.createElement( "fxchannel" ), send = doc.createElement( "send" );
			const QJsonObject one = wanted[i].toObject();
			if( one["number"].toInt() != i ) { fail( QString( "the number of the new channel must be %1" ).arg( i ) ); }
			added.setAttribute( "num", i );
			added.setAttribute( "volume", 1 );
			added.setAttribute( "muted", 0 );
			added.setAttribute( "soloed", 0 );
			added.appendChild( doc.createElement( "fxchain" ) ).toElement().setAttribute( "numofeffects", 0 );
			send.setAttribute( "channel", 0 );
			send.setAttribute( "amount", 1 );
			added.appendChild( send );
			song.firstChildElement( "fxmixer" ).appendChild( added );
			channels << added;
			wanted[i] = over( QJsonObject{ { "volume", 1 }, { "muted", false } }, one );
		}
		for( int i = 0; i < channels.size(); ++i )
		{
			const QJsonObject one = wanted[i].toObject();
			allowKeys( one, { "name", "number", "volume", "muted", "effects" } );
			if( valueText( one["number"] ) != channels[i].attribute( "num" ) ) { fail( "channels are sorted in LMMS" ); }
			QDomElement channel = channels[i];
			channel.setAttribute( "name", one["name"].toString() );
			if( holds( channel, "volume" ) )
			{
				if( !one["volume"].isDouble() ) { fail( one["name"].toString() + ": \"volume\" must be a number" ); }
				putValue( channel, "volume", valueText( one["volume"] ) );
			}
			if( holds( channel, "muted" ) ) { putValue( channel, "muted", one["muted"].toBool() ? "1" : "0" ); }
			putEffects( channel.firstChildElement( "fxchain" ), one["effects"] );
		}
	} );

	QSet<QString> listed;
	const auto load = [&]( const QString & name, bool inBeats ) {
		QDomElement track;
		guarded( name, [&]() {
			if( listed.contains( name ) ) { fail( "it is listed twice in song.json" ); }
			listed << name;
			QJsonObject json = parsed( parts, name );
			QDomElement shell;
			if( parts.contains( internalFile( name ) ) )
			{
				shell = xmlOf( doc, parts, internalFile( name ) );
			}
			else
			{
				// a new track starts as a copy of one that plays the same instrument, or as LMMS creates it
				const QString plugin = json["plugin"].toString(), instrument = json["instrument"].toString();
				for( auto it = parts.begin(); shell.isNull() && it != parts.end(); ++it )
				{
					if( !it.key().startsWith( inBeats ? "drums/" : "tracks/" ) || !parts.contains( internalFile( it.key() ) ) ) { continue; }
					const QJsonObject other = QJsonDocument::fromJson( it.value() ).object();
					if( other["instrument"].toString() == instrument && other["plugin"].toString() == plugin && other["type"] == json["type"] )
					{
						shell = xmlOf( doc, parts, internalFile( it.key() ) );
					}
				}
				QJsonObject usual = { { "volume", 100 }, { "pan", 0 }, { "channel", 0 }, { "muted", false } };
				if( shell.isNull() )
				{
					if( json["type"].toString() != "instrument" ) { fail( "no track of that type to copy; add it in LMMS" ); }
					QString error;
					const QDomElement track = PluginCatalog::track( doc, instrument, plugin, error );
					if( track.isNull() ) { fail( error ); }
					const TrackJson fresh = trackJson( track, barTicks, inBeats, 0 );
					shell = fresh.shell;
					usual = fresh.json;
					usual.remove( "blocks" );
				}
				const QJsonObject knobs = over( usual["knobs"].toObject(), json["knobs"].toObject() );
				json = over( usual, json );
				json["knobs"] = knobs;
			}
			track = trackXml( doc, json, shell, barTicks, inBeats );
		} );
		return track;
	};

	QDomElement container = song.firstChildElement( "trackcontainer" );
	QList<QDomElement> beatShells = children( container, "track" );
	for( const QDomElement & shell : beatShells ) { container.removeChild( shell ); }
	const QDomElement rackShell = [&]() {
		for( const QDomElement & shell : beatShells )
		{
			const QDomElement rack = shell.firstChildElement( "bbtrack" ).firstChildElement( "trackcontainer" );
			if( !rack.isNull() ) { return rack.cloneNode( false ).toElement(); }
		}
		return QDomElement();
	}();

	QList<QDomElement> drums;
	QStringList drumNames;
	for( const QJsonValue & name : songJson["drums"].toArray() )
	{
		drums << load( name.toString(), true );
		drumNames << QFileInfo( name.toString() ).completeBaseName();
	}

	QJsonArray beats;
	QList<QDomElement> beatTracks;
	guarded( "beats.json", [&]() {
		beatsJson = parsed( parts, file );
		allowKeys( beatsJson, { "hits", "beats" } );
		beats = beatsJson["beats"].toArray();
		QMap<QChar, int> volumes;
		const QJsonObject hits = beatsJson["hits"].toObject();
		for( auto it = hits.begin(); it != hits.end(); ++it )
		{
			if( it.key().size() != 1 || it.key() == "." || it.key() == " " ) { fail( "a hit is one letter, not \"" + it.key() + "\"" ); }
			volumes[it.key()[0]] = integer( it.value(), 0, 200, "hit " + it.key() );
		}
		if( beats.size() < beatShells.size() ) { fail( "beats are removed in LMMS; a new one goes at the end" ); }
		for( int i = 0; i < beats.size(); ++i )
		{
			const QJsonObject beat = beats[i].toObject();
			const QString where = "beat \"" + beat["name"].toString() + "\": ";
			try
			{
				allowKeys( beat, { "name", "bars", "muted", "steps" } );
				QDomElement track = i < beatShells.size() ? beatShells[i] : QDomElement();
				if( track.isNull() )
				{
					track = doc.createElement( "track" );
					track.setAttribute( "type", 1 );
					track.setAttribute( "muted", 0 );
					track.setAttribute( "solo", 0 );
					track.appendChild( doc.createElement( "bbtrack" ) );
				}
				track.setAttribute( "name", beat["name"].toString() );
				if( holds( track, "muted" ) ) { putValue( track, "muted", beat["muted"].toBool() ? "1" : "0" ); }
				putPlaces( doc, track, beat["bars"].toArray(), barTicks );
				const QJsonObject rows = beat["steps"].toObject();
				allowKeys( rows, drumNames );
				for( int d = 0; d < drums.size(); ++d )
				{
					if( drums[d].isNull() || drums[d].attribute( "type" ) != "0" || rows[drumNames[d]].isNull() ) { continue; }
					drums[d].appendChild( rowXml( doc, rows[drumNames[d]], volumes, drums[d].attribute( "name" ), i, barTicks ) );
				}
				beatTracks << track;
			}
			catch( const Problem & problem ) { fail( where + problem.text ); }
		}
	} );
	if( !beatTracks.isEmpty() && !rackShell.isNull() )
	{
		QDomElement box = beatTracks[0].firstChildElement( "bbtrack" );
		QDomElement rack = box.firstChildElement( "trackcontainer" );
		if( rack.isNull() ) { rack = box.appendChild( rackShell ).toElement(); }
		for( const QDomElement & drum : drums ) { if( !drum.isNull() ) { rack.appendChild( drum ); } }
	}

	int placed = 0;
	for( const QJsonValue & value : songJson["tracks"].toArray() )
	{
		const QString name = value.toString();
		if( !name.startsWith( "beat:" ) )
		{
			const QDomElement track = load( name, false );
			if( !track.isNull() ) { container.appendChild( track ); }
		}
		else if( name != QString( "beat:%1" ).arg( placed ) )
		{
			errors << "song.json: beats must stay in order; expected \"beat:" + QString::number( placed ) + "\", not \"" + name + "\"";
		}
		else if( placed < beatTracks.size() ) { container.appendChild( beatTracks[placed++] ); }
	}
	for( ; placed < beatTracks.size(); ++placed ) { container.appendChild( beatTracks[placed] ); }

	for( auto it = parts.begin(); it != parts.end(); ++it )
	{
		if( ( it.key().startsWith( "tracks/" ) || it.key().startsWith( "drums/" ) ) && !listed.contains( it.key() ) )
		{
			errors << it.key() + ": it is not listed in song.json";
		}
	}
	return doc;
}


void ModularProject::refit( const QDomDocument & project )
{
	const QDomNodeList all = project.elementsByTagName( "instrument" );
	for( int i = 0; i < all.count(); ++i )
	{
		const QDomElement one = all.item( i ).toElement();
		if( PluginCatalog::needsRefit( one ) ) { PluginCatalog::refit( one ); }
	}
}


ModularProject::Names ModularProject::names( const Parts & parts )
{
	Names out;
	const QJsonObject song = QJsonDocument::fromJson( parts["song.json"] ).object();
	for( const QJsonValue & name : song["tracks"].toArray() )
	{
		if( !name.toString().startsWith( "beat:" ) ) { out.tracks << name.toString(); }
	}
	for( const QJsonValue & name : song["drums"].toArray() ) { out.drums << name.toString(); }
	return out;
}


ModularProject::Parts ModularProject::readParts( const QString & dir )
{
	Parts parts;
	const QDir base( dir );
	QDirIterator it( dir, { "*.json", "*.xml" }, QDir::Files, QDirIterator::Subdirectories );
	while( it.hasNext() )
	{
		const QString path = base.relativeFilePath( it.next() );
		const QString top = path.section( '/', 0, 0 );
		QFile file( it.filePath() );
		if( ( top == "tracks" || top == "drums" || top == "internal" || path == "song.json" || path == "mixer.json" || path == "beats.json" ) &&
			file.open( QIODevice::ReadOnly ) )
		{
			parts[path] = file.readAll();
		}
	}
	return parts;
}


bool ModularProject::writeParts( const QString & dir, const Parts & parts, QString & error )
{
	if( parts.contains( "error" ) )
	{
		error = "the project could not be stored without loss: " + QString::fromUtf8( parts["error"] );
		return false;
	}
	const QDir base( dir );
	const Parts old = readParts( dir );
	for( auto it = parts.begin(); it != parts.end(); ++it )
	{
		if( old.contains( it.key() ) && old[it.key()] == it.value() ) { continue; }
		const QString path = base.filePath( it.key() );
		QDir().mkpath( QFileInfo( path ).path() );
		QSaveFile file( path );
		if( !file.open( QIODevice::WriteOnly ) || file.write( it.value() ) != it.value().size() || !file.commit() )
		{
			error = path + ": " + file.errorString();
			return false;
		}
	}
	for( auto it = old.begin(); it != old.end(); ++it )
	{
		if( !parts.contains( it.key() ) ) { QFile::remove( base.filePath( it.key() ) ); }
	}
	return true;
}


namespace
{

// blocks are matched by where they start and beats, channels and effects by their order
QString itemKey( const QString & list, const QJsonValue & item, int index )
{
	const QJsonObject object = item.toObject();
	return list == "blocks" ? QString( "bar %1 %2" ).arg( object["bar"].toInt() ).arg( compact( object["at"] ) ) :
		list == "tracks" || list == "drums" ? item.toString() : QString::number( index );
}

struct Four
{
	QJsonValue baseMine, mine, baseTheirs, theirs;

	template<class F> Four each( F f ) const { return { f( baseMine ), f( mine ), f( baseTheirs ), f( theirs ) }; }
} ;

struct Merger
{
	QStringList & conflicts;
	bool preferTheirs;

	QJsonValue value( const Four & v, const QString & key, const QString & where )
	{
		if( v.mine == v.theirs || v.theirs == v.baseTheirs ) { return v.mine; }
		if( v.mine == v.baseMine ) { return v.theirs; }
		if( v.mine.isObject() && v.theirs.isObject() )
		{
			QJsonObject out;
			for( const QString & name : ( v.mine.toObject().keys() + v.theirs.toObject().keys() ).toSet() )
			{
				const QJsonValue one = value( v.each( [&]( const QJsonValue & side ) { return side.toObject().value( name ); } ), name, where + " > " + name );
				if( !one.isUndefined() ) { out[name] = one; }
			}
			return out;
		}
		static const QStringList lists = { "blocks", "beats", "channels", "effects", "tracks", "drums" };
		if( v.mine.isArray() && v.theirs.isArray() && lists.contains( key ) )
		{
			return list( v, key, where );
		}
		conflicts << where;
		return preferTheirs ? v.theirs : v.mine;
	}

	QJsonArray list( const Four & v, const QString & key, const QString & where )
	{
		QStringList order;
		for( const QJsonValue & side : { v.mine, v.theirs } )
		{
			const QJsonArray items = side.toArray();
			for( int i = 0; i < items.size(); ++i )
			{
				if( !order.contains( itemKey( key, items[i], i ) ) ) { order << itemKey( key, items[i], i ); }
			}
		}
		QJsonArray out;
		for( const QString & name : order )
		{
			const Four item = v.each( [&]( const QJsonValue & side ) {
				const QJsonArray items = side.toArray();
				for( int i = 0; i < items.size(); ++i )
				{
					if( itemKey( key, items[i], i ) == name ) { return QJsonValue( items[i] ); }
				}
				return QJsonValue( QJsonValue::Undefined );
			} );
			const QJsonValue one = value( item, QString(), where + " > " + name );
			if( !one.isUndefined() ) { out << one; }
		}
		return out;
	}
} ;

}	// namespace


ModularProject::Parts ModularProject::merge( const Sides & sides, QStringList & conflicts, bool preferTheirs )
{
	Merger merger = { conflicts, preferTheirs };
	Parts out;
	for( const QString & file : ( sides.mine.keys() + sides.theirs.keys() ).toSet() )
	{
		const bool json = file.endsWith( ".json" );
		const auto read = [&]( const Parts & parts ) {
			return !parts.contains( file ) ? QJsonValue( QJsonValue::Undefined ) : json ? QJsonValue( QJsonDocument::fromJson( parts[file] ).object() ) :
				QJsonValue( QString::fromUtf8( parts[file] ) );
		};
		QStringList ignored;
		Merger quiet = { ignored, preferTheirs };	// internal files are nobody's edit
		const QJsonValue merged = ( json ? merger : quiet ).value( { read( sides.baseMine ), read( sides.mine ), read( sides.baseTheirs ), read( sides.theirs ) }, QString(), file );
		if( !merged.isUndefined() ) { out[file] = json ? fileJson( merged.toObject() ) : merged.toString().toUtf8(); }
	}
	return out;
}


bool ModularProject::isCommand( const QString & action )
{
	return QStringList( { "split", "join", "check", "sync" } ).contains( action );
}


namespace
{

// leaves a request in the parts and waits for the LMMS that has the project open
int askOpenLmms( const QString & dir )
{
	const QDir box( QDir( dir ).filePath( ".sync" ) );
	const QString token = QString::number( QDateTime::currentMSecsSinceEpoch() );
	QDir().mkpath( box.path() );
	QFile::remove( box.filePath( "result" ) );
	QSaveFile request( box.filePath( "request" ) );
	if( !request.open( QIODevice::WriteOnly ) || request.write( token.toUtf8() ) < 0 || !request.commit() )
	{
		fprintf( stderr, "%s: cannot be written\n", box.path().toUtf8().constData() );
		return EXIT_FAILURE;
	}
	for( int waited = 0; waited < 10000; waited += 100 )
	{
		QThread::msleep( 100 );
		QFile result( box.filePath( "result" ) );
		if( !result.open( QIODevice::ReadOnly ) ) { continue; }
		const QJsonObject answer = QJsonDocument::fromJson( result.readAll() ).object();
		if( answer["token"].toString() != token ) { continue; }
		for( const QJsonValue & error : answer["errors"].toArray() ) { fprintf( stderr, "%s\n", error.toString().toUtf8().constData() ); }
		for( const QJsonValue & place : answer["conflicts"].toArray() )
		{
			printf( "conflict, the version in LMMS stays: %s\n", place.toString().toUtf8().constData() );
		}
		if( answer["errors"].toArray().isEmpty() ) { printf( "ok\n" ); return EXIT_SUCCESS; }
		return EXIT_FAILURE;
	}
	QFile::remove( box.filePath( "request" ) );
	fprintf( stderr, "no LMMS has this project open; edit the files and use \"check\"\n" );
	return EXIT_FAILURE;
}

}	// namespace


int ModularProject::commandLine( const QString & action, const QStringList & arguments )
{
	const auto say = []( FILE * to, const QString & text ) { fprintf( to, "%s\n", text.toUtf8().constData() ); };
	const bool alone = action == "check" || action == "sync";
	const int wanted = alone ? 1 : 2;
	if( arguments.size() != wanted )
	{
		say( stderr, alone ? "usage: " + action + " <project.mmp>" : "usage: " + action + " <in.mmp> <out.mmp>" );
		return EXIT_FAILURE;
	}
	const QString in = arguments[0], out = arguments.value( 1 );
	QFile source( in );
	if( !source.open( QIODevice::ReadOnly ) )
	{
		say( stderr, in + ": cannot be read" );
		return EXIT_FAILURE;
	}
	QDomDocument index;
	const bool modular = index.setContent( source.readAll() ) && isIndex( index );
	source.close();
	if( modular == ( action == "split" ) )
	{
		say( stderr, in + ( modular ? ": it is already modular" : ": it is not a modular project" ) );
		return EXIT_FAILURE;
	}
	if( action == "sync" ) { return askOpenLmms( partsDir( in, index ) ); }
	if( action != "check" && QFileInfo::exists( out ) )
	{
		say( stderr, out + ": it already exists, nothing was written" );
		return EXIT_FAILURE;
	}
	if( modular )
	{
		QStringList errors;
		const QDomDocument whole = join( readParts( partsDir( in, index ) ), errors );
		for( const QString & error : errors ) { say( stderr, error ); }
		if( !errors.isEmpty() ) { return EXIT_FAILURE; }
		if( action == "check" ) { say( stdout, "ok" ); return EXIT_SUCCESS; }
		refit( whole );
		QSaveFile file( out );
		if( !file.open( QIODevice::WriteOnly ) || file.write( whole.toByteArray( 2 ) ) < 0 || !file.commit() )
		{
			say( stderr, out + ": cannot be written" );
			return EXIT_FAILURE;
		}
		return EXIT_SUCCESS;
	}
	DataFile whole( in );
	if( whole.head().isNull() ) { return EXIT_FAILURE; }
	QString error;
	if( !writeParts( QFileInfo( out ).absoluteDir().filePath( defaultPartsDir( out ) ), split( whole ), error ) )
	{
		say( stderr, error );
		return EXIT_FAILURE;
	}
	QSaveFile file( out );
	const QByteArray text = indexFor( out );
	if( !file.open( QIODevice::WriteOnly ) || file.write( text ) != text.size() || !file.commit() )
	{
		say( stderr, out + ": cannot be written" );
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
