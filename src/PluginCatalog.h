/*
 * PluginCatalog.h - which instruments and effects there are, and what each one takes
 *
 * This file is part of LMMS-IA, a patch for LMMS - https://lmms.io
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PLUGIN_CATALOG_H
#define PLUGIN_CATALOG_H

#include <QDomElement>
#include <QJsonObject>
#include <QList>
#include <QStringList>


//! LMMS only knows the knobs of a plugin once it runs, so each one is started once in a
//! process of its own and what it says is remembered. LV2 plugins describe themselves.
class PluginCatalog
{
public:
	struct Knob
	{
		int index;
		QString name;
		QString symbol;
		double initial;
		double low;
		double high;
	} ;

	struct Lv2
	{
		QString uri;
		QString name;
		QString manifest;
		QList<Knob> knobs;

		QString shortName() const { return uri.section( '/', -1 ); }
	} ;

	//! An instrument track as LMMS creates it; plugin is the LV2 inside a Carla rack
	static QDomElement track( QDomDocument & doc, const QString & instrument, const QString & plugin, QString & error );
	static QDomElement effect( QDomDocument & doc, const QString & name, QString & error );

	//! By URI or by its last part; the uri is empty if it is not installed
	static Lv2 lv2( const QString & uriOrName );
	//! Changes whenever an LV2 plugin is installed, rebuilt or removed
	static QString lv2Signature();
	//! Changes when that plugin is rebuilt; empty while it is being replaced
	static QString fileSignature( const QString & manifest );

	//! The parameters of the plugin of a Carla rack as it is installed now. Values are kept
	//! by name: Faust renumbers the symbols whenever a knob is added.
	static void refit( const QDomElement & instrument );
	static bool needsRefit( const QDomElement & instrument );

	static bool isCommand( const QString & action );
	static int commandLine( const QString & action, const QStringList & arguments );
} ;


#endif
