/*
    OWFS -- One-Wire filesystem
    OWHTTPD -- One-Wire Web Server
    Written 2003 Paul H Alfille
	email: paul.alfille@gmail.com
	Released under the GPL
	See the header file: ow.h for full attribution
	1wire/iButton system from Dallas Semiconductor
*/

/* General Device File format:
    This device file corresponds to a specific 1wire/iButton chip type
	( or a closely related family of chips )

	The connection to the larger program is through the "device" data structure,
	  which must be declared in the acompanying header file.

	The device structure holds the
	  family code,
	  name,
	  device type (chip, interface or pseudo)
	  number of properties,
	  list of property structures, called "filetype".

	Each filetype structure holds the
	  name,
	  estimated length (in bytes),
	  aggregate structure pointer,
	  data format,
	  read function,
	  write funtion,
	  generic data pointer

	The aggregate structure, is present for properties that several members
	(e.g. pages of memory or entries in a temperature log. It holds:
	  number of elements
	  whether the members are lettered or numbered
	  whether the elements are stored together and split, or separately and joined
*/

/* DS2401 Simple ID device */
/* Also needed for all others */

/* Teracom 1-Wire sensors (version 3 and newer) also carry family code 01:
 * their ROM code comes from a DS2401.
 * Protocol: "1-Wire Teracom sensors, Protocol specification", revision 1.13, May 2026.
 *
 * A sensor answers Read functional register [93h] with its firmware version
 * and a sub-family code. The sub-family code tells which sensor it is and
 * therefore how to read the scratchpad. The properties of a sensor are in a
 * subdirectory named after its model:
 *   FF  TSH202, TSH202B, TSH206  TSH202/temperature, TSH202/humidity
 *   CE  TSH230                   TSH230/temperature, TSH230/humidity
 *   E7  TSL200                   TSL200/illuminance
 *   EA  TST200                   TST200/temperature
 *   FC  TSP200                   TSP200/pressure
 *   FB  TSC200, AC               TSC200/current
 *   FA  TSC200, DC               TSC200/current
 *   F3  TSV200                   TSV200/volts
 *   C4  TSM400                   TSM400/CO2, TSM400/pressure
 *   any other code               Teracom/ with the raw scratchpad only
 * A plain DS2401 does not answer, so it shows none of these subdirectories.
 */

/* ------- Prototypes ----------- */

	/* All from ow_xxxx.c file */

#include <config.h>
#include "owfs_config.h"
#include "ow_2401.h"

/* Teracom sensors */
READ_FUNCTION(FS_r_value);
READ_FUNCTION(FS_r_scratchpad);
READ_FUNCTION(FS_r_user);
WRITE_FUNCTION(FS_w_user);
READ_FUNCTION(FS_r_convert_time);
WRITE_FUNCTION(FS_w_convert_time);
READ_FUNCTION(FS_r_device_type);
READ_FUNCTION(FS_r_firmware);
READ_FUNCTION(FS_r_sub_family);

static enum e_visibility VISIBLE_TSH202( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TSH230( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TSL200( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TST200( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TSP200( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TSC200( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TSV200( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_TSM400( const struct parsedname * pn ) ;
static enum e_visibility VISIBLE_UNKNOWN( const struct parsedname * pn ) ;

/* ------- Structures ----------- */

/* Function commands (specification, 4.3) */
#define _1W_TERACOM_CONVERT                   0x44
#define _1W_TERACOM_READ_SCRATCHPAD           0xBE
#define _1W_TERACOM_WRITE_SCRATCHPAD          0x4E
#define _1W_TERACOM_READ_FUNCTIONAL_REGISTER  0x93

/* Scratchpad (specification, 3): value bytes 0-3, user bytes 4-5, reserved 6-7, CRC 8.
 * The TSM400 has a "service byte" in byte 7. Its meaning is not given, so it is
 * left to the raw scratchpad. */
#define _TERACOM_SCRATCHPAD_LENGTH  9
#define _TERACOM_USER_OFFSET        4
#define _TERACOM_USER_LENGTH        2

/* Functional register (specification, 4.3.4): firmware high, firmware low, sub-family code, CRC */
#define _TERACOM_REGISTER_LENGTH    4

/* Property lengths */
#define _TERACOM_TYPE_LENGTH        24	// "TSH202/TSH202B/TSH206"
#define _TERACOM_FIRMWARE_LENGTH    7	// "255.255"
#define _TERACOM_SUB_FAMILY_LENGTH  2	// two hex digits, like "family"

/* Conversion: the specification does not give the time. By default the same
 *   allowance owfs uses for a 12 bit DS18B20. Can be changed for each sensor
 *   while running, see "conversion_time".
 * EEPROM: after Write Scratchpad the master keeps a strong pull-up on the bus
 *   for at least 10 ms (specification, 4.3.3). Twice that, to be sure. */
#define _TERACOM_CONVERT_MSEC       1000
#define _TERACOM_CONVERT_MSEC_MAX   10000	// the bus is busy all that time
#define _TERACOM_EEPROM_MSEC        20

/* Sensor models. Each has a subdirectory of its own, the way the sensors
 * built around a DS2438 have. */
enum teracom_model_number {
	teracom_TSH202,			// and TSH202B, TSH206: same sub-family code, same data
	teracom_TSH230,
	teracom_TSL200,
	teracom_TST200,
	teracom_TSP200,
	teracom_TSC200,
	teracom_TSV200,
	teracom_TSM400,
	teracom_UNKNOWN,		// a sub-family code that the specification does not list
};

/* What a sensor can measure */
enum teracom_value {
	teracom_temperature,
	teracom_humidity,
	teracom_illuminance,
	teracom_pressure,
	teracom_current,
	teracom_voltage,
	teracom_CO2,
};

/* The "data" field of a property tells whose subdirectory the property is in
 * and, for a measured value, which value it is */
#define _TERACOM_DATA( model, value )  {.i = ( (model) << 4 ) | (value), }
#define _TERACOM_DATA_MODEL( i )       ( (enum teracom_model_number) ( (i) >> 4 ) )
#define _TERACOM_DATA_VALUE( i )       ( (enum teracom_value) ( (i) & 0x0F ) )

/* One measured value inside the scratchpad, least significant byte first */
struct teracom_field {
	enum teracom_value value ;
	BYTE offset ;			// first scratchpad byte
	BYTE length ;			// 2 or 4 bytes
	BYTE is_signed ;
	_FLOAT scale ;			// raw value * scale = C, %RH, lux, hPa (mbar), A, V, ppm
};

/* A sub-family code and the name that goes with it */
struct teracom_code {
	BYTE sub_family ;
	const char * device_type ;
};

#define _TERACOM_MAX_CODES   2
#define _TERACOM_MAX_FIELDS  2

struct teracom_model {
	BYTE codes ;
	struct teracom_code code[_TERACOM_MAX_CODES] ;
	BYTE fields ;
	struct teracom_field field[_TERACOM_MAX_FIELDS] ;
};

/* Appendix of the specification, one sensor per page */
static const struct teracom_model teracom_models[] = {
	[teracom_TSH202] = { 1, { { 0xFF, "TSH202/TSH202B/TSH206", }, }, 2, {
		{ teracom_temperature, 0, 2, 1, 0.0625, },
		{ teracom_humidity,    2, 2, 0, 0.0625, }, }, },
	[teracom_TSH230] = { 1, { { 0xCE, "TSH230", }, }, 2, {
		{ teracom_temperature, 0, 2, 1, 0.0625, },
		{ teracom_humidity,    2, 2, 0, 0.0625, }, }, },
	[teracom_TSL200] = { 1, { { 0xE7, "TSL200", }, }, 1, {
		{ teracom_illuminance, 0, 4, 0, 0.0625, }, }, },
	[teracom_TST200] = { 1, { { 0xEA, "TST200", }, }, 1, {
		{ teracom_temperature, 0, 4, 1, 0.0009765625, }, }, },
	[teracom_TSP200] = { 1, { { 0xFC, "TSP200", }, }, 1, {
		{ teracom_pressure,    0, 4, 0, 0.1, }, }, },
	[teracom_TSC200] = { 2, { { 0xFB, "TSC200 AC", }, { 0xFA, "TSC200 DC", }, }, 1, {
		{ teracom_current,     0, 4, 0, 0.0009765625, }, }, },
	// bytes 2-3 of the TSV200 are reserved and not empty
	[teracom_TSV200] = { 1, { { 0xF3, "TSV200-60i", }, }, 1, {
		{ teracom_voltage,     0, 2, 0, 0.01, }, }, },
	[teracom_TSM400] = { 1, { { 0xC4, "TSM400-1-CP", }, }, 2, {
		{ teracom_CO2,         0, 2, 0, 1.0, },
		{ teracom_pressure,    2, 2, 0, 1.0, }, }, },
};
#define _TERACOM_MODELS  ( (int) ( sizeof(teracom_models) / sizeof(teracom_models[0]) ) )

/* Contents of the functional register, without the CRC */
struct teracom_identity {
	BYTE firmware_high ;
	BYTE firmware_low ;
	BYTE sub_family ;
};

/* Scratchpad after a conversion, and when it was read */
struct teracom_sample {
	time_t taken ;
	BYTE scratchpad[_TERACOM_SCRATCHPAD_LENGTH] ;
};

/* Internal properties */
Make_SlaveSpecificTag(TID, fc_persistent);	// identity of a Teracom sensor -- read once
Make_SlaveSpecificTag(TNO, fc_volatile);	// no answer to the identity request -- a plain DS2401
Make_SlaveSpecificTag(TSS, fc_volatile);	// latest sample
Make_SlaveSpecificTag(TCT, fc_persistent);	// conversion time, if it was set

/* The subdirectory of a model with the properties that every sensor has */
#define F_TERACOM( dir, model ) \
	{dir, PROPERTY_LENGTH_SUBDIR, NON_AGGREGATE, ft_subdir, fc_subdir, NO_READ_FUNCTION, NO_WRITE_FUNCTION, VISIBLE_##model, NO_FILETYPE_DATA, }, \
	{dir "/scratchpad", _TERACOM_SCRATCHPAD_LENGTH, NON_AGGREGATE, ft_binary, fc_link, FS_r_scratchpad, NO_WRITE_FUNCTION, VISIBLE_##model, _TERACOM_DATA(teracom_##model, 0), }, \
	{dir "/user_bytes", _TERACOM_USER_LENGTH, NON_AGGREGATE, ft_binary, fc_stable, FS_r_user, FS_w_user, VISIBLE_##model, _TERACOM_DATA(teracom_##model, 0), }, \
	{dir "/conversion_time", PROPERTY_LENGTH_UNSIGNED, NON_AGGREGATE, ft_unsigned, fc_link, FS_r_convert_time, FS_w_convert_time, VISIBLE_##model, _TERACOM_DATA(teracom_##model, 0), }, \
	{dir "/device_type", _TERACOM_TYPE_LENGTH, NON_AGGREGATE, ft_ascii, fc_link, FS_r_device_type, NO_WRITE_FUNCTION, VISIBLE_##model, _TERACOM_DATA(teracom_##model, 0), }, \
	{dir "/firmware_version", _TERACOM_FIRMWARE_LENGTH, NON_AGGREGATE, ft_ascii, fc_link, FS_r_firmware, NO_WRITE_FUNCTION, VISIBLE_##model, _TERACOM_DATA(teracom_##model, 0), }, \
	{dir "/sub_family_code", _TERACOM_SUB_FAMILY_LENGTH, NON_AGGREGATE, ft_ascii, fc_link, FS_r_sub_family, NO_WRITE_FUNCTION, VISIBLE_##model, _TERACOM_DATA(teracom_##model, 0), }

/* A measured value in the subdirectory of a model */
#define F_TERACOM_VALUE( dir, model, name, value, length, format ) \
	{dir "/" name, length, NON_AGGREGATE, format, fc_link, FS_r_value, NO_WRITE_FUNCTION, VISIBLE_##model, _TERACOM_DATA(teracom_##model, value), }

static struct filetype DS2401[] = {
	F_STANDARD,

	F_TERACOM("TSH202", TSH202),
	F_TERACOM_VALUE("TSH202", TSH202, "temperature", teracom_temperature, PROPERTY_LENGTH_TEMP, ft_temperature),
	F_TERACOM_VALUE("TSH202", TSH202, "humidity", teracom_humidity, PROPERTY_LENGTH_FLOAT, ft_float),

	F_TERACOM("TSH230", TSH230),
	F_TERACOM_VALUE("TSH230", TSH230, "temperature", teracom_temperature, PROPERTY_LENGTH_TEMP, ft_temperature),
	F_TERACOM_VALUE("TSH230", TSH230, "humidity", teracom_humidity, PROPERTY_LENGTH_FLOAT, ft_float),

	F_TERACOM("TSL200", TSL200),
	F_TERACOM_VALUE("TSL200", TSL200, "illuminance", teracom_illuminance, PROPERTY_LENGTH_FLOAT, ft_float),

	F_TERACOM("TST200", TST200),
	F_TERACOM_VALUE("TST200", TST200, "temperature", teracom_temperature, PROPERTY_LENGTH_TEMP, ft_temperature),

	F_TERACOM("TSP200", TSP200),
	F_TERACOM_VALUE("TSP200", TSP200, "pressure", teracom_pressure, PROPERTY_LENGTH_PRESSURE, ft_pressure),

	F_TERACOM("TSC200", TSC200),
	F_TERACOM_VALUE("TSC200", TSC200, "current", teracom_current, PROPERTY_LENGTH_FLOAT, ft_float),

	F_TERACOM("TSV200", TSV200),
	F_TERACOM_VALUE("TSV200", TSV200, "volts", teracom_voltage, PROPERTY_LENGTH_FLOAT, ft_float),

	F_TERACOM("TSM400", TSM400),
	F_TERACOM_VALUE("TSM400", TSM400, "CO2", teracom_CO2, PROPERTY_LENGTH_FLOAT, ft_float),
	F_TERACOM_VALUE("TSM400", TSM400, "pressure", teracom_pressure, PROPERTY_LENGTH_PRESSURE, ft_pressure),

	F_TERACOM("Teracom", UNKNOWN),
};

DeviceEntry(01, DS2401, NO_GENERIC_READ, NO_GENERIC_WRITE);

static struct filetype DS1420[] = {
	F_STANDARD,
};

DeviceEntry(81, DS1420, NO_GENERIC_READ, NO_GENERIC_WRITE);

/* ------- Functions ------------ */

static GOOD_OR_BAD OW_identity( struct teracom_identity * identity, const struct parsedname *pn ) ;
static GOOD_OR_BAD OW_model_identity( struct teracom_identity * identity, const struct parsedname *pn ) ;
static GOOD_OR_BAD OW_r_functional_register( BYTE * data, const struct parsedname *pn ) ;
static UINT OW_convert_time( const struct parsedname *pn ) ;
static GOOD_OR_BAD OW_convert( const struct parsedname *pn ) ;
static GOOD_OR_BAD OW_r_scratchpad( BYTE * data, const struct parsedname *pn ) ;
static GOOD_OR_BAD OW_sample( BYTE * scratchpad, const struct parsedname *pn ) ;
static GOOD_OR_BAD OW_w_user( const BYTE * user, const struct parsedname *pn ) ;

/* Model that a sub-family code belongs to */
static enum teracom_model_number Teracom_model_number( BYTE sub_family )
{
	int m ;

	for ( m = 0 ; m < _TERACOM_MODELS ; ++m ) {
		int c ;
		for ( c = 0 ; c < teracom_models[m].codes ; ++c ) {
			if ( teracom_models[m].code[c].sub_family == sub_family ) {
				return (enum teracom_model_number) m ;
			}
		}
	}
	return teracom_UNKNOWN ;
}

/* Where a model keeps the value, or NULL if it does not measure it */
static const struct teracom_field * Teracom_field( enum teracom_model_number model, enum teracom_value value )
{
	if ( (int) model < _TERACOM_MODELS ) {
		int f ;
		for ( f = 0 ; f < teracom_models[model].fields ; ++f ) {
			if ( teracom_models[model].field[f].value == value ) {
				return &(teracom_models[model].field[f]) ;
			}
		}
	}
	return NULL ;
}

static _FLOAT Teracom_decode( const struct teracom_field * field, const BYTE * scratchpad )
{
	const BYTE * raw = &scratchpad[field->offset] ;
	_FLOAT number ;

	if ( field->length == 2 ) {
		number = field->is_signed ? (_FLOAT) UT_int16(raw) : (_FLOAT) UT_uint16(raw) ;
	} else {
		number = field->is_signed ? (_FLOAT) UT_int32(raw) : (_FLOAT) UT_uint32(raw) ;
	}
	return number * field->scale ;
}

/* The subdirectory of a model, and everything in it, is listed only for a sensor of that model */
static enum e_visibility Teracom_visible( enum teracom_model_number model, const struct parsedname * pn )
{
	struct teracom_identity identity ;

	if ( BAD( OW_identity( &identity, pn ) ) ) {
		return visible_not_now ;
	}
	return ( Teracom_model_number( identity.sub_family ) == model ) ? visible_now : visible_not_now ;
}

#define VISIBLE_FN( model )  static enum e_visibility VISIBLE_##model( const struct parsedname * pn ) {\
	return Teracom_visible( teracom_##model, pn ) ; }

VISIBLE_FN( TSH202 )
VISIBLE_FN( TSH230 )
VISIBLE_FN( TSL200 )
VISIBLE_FN( TST200 )
VISIBLE_FN( TSP200 )
VISIBLE_FN( TSC200 )
VISIBLE_FN( TSV200 )
VISIBLE_FN( TSM400 )
VISIBLE_FN( UNKNOWN )

/* Visibility only hides a property from the directory listing: it can still be
 * read by name, and so can a property in the subdirectory of another model.
 * So every function checks for itself that the device is a sensor of the model
 * in whose subdirectory the property is. */
static GOOD_OR_BAD OW_model_identity( struct teracom_identity * identity, const struct parsedname *pn )
{
	if ( pn->selected_filetype == NO_FILETYPE ) {
		return gbBAD ;
	}
	RETURN_BAD_IF_BAD( OW_identity( identity, pn ) ) ;
	if ( Teracom_model_number( identity->sub_family ) != _TERACOM_DATA_MODEL( pn->selected_filetype->data.i ) ) {
		return gbBAD ;
	}
	return gbGOOD ;
}

static ZERO_OR_ERROR FS_r_value(struct one_wire_query *owq)
{
	struct parsedname * pn = PN(owq) ;
	struct teracom_identity identity ;
	const struct teracom_field * field ;
	BYTE scratchpad[_TERACOM_SCRATCHPAD_LENGTH] ;

	if ( BAD( OW_model_identity( &identity, pn ) ) ) {
		return -ENOENT ;
	}
	field = Teracom_field( _TERACOM_DATA_MODEL( pn->selected_filetype->data.i ), _TERACOM_DATA_VALUE( pn->selected_filetype->data.i ) ) ;
	if ( field == NULL ) {
		return -ENOENT ;
	}
	RETURN_ERROR_IF_BAD( OW_sample( scratchpad, pn ) ) ;

	OWQ_F(owq) = Teracom_decode( field, scratchpad ) ;
	return 0 ;
}

/* The sample as the sensor sent it, for sub-family codes newer than this file */
static ZERO_OR_ERROR FS_r_scratchpad(struct one_wire_query *owq)
{
	struct parsedname * pn = PN(owq) ;
	struct teracom_identity identity ;
	BYTE scratchpad[_TERACOM_SCRATCHPAD_LENGTH] ;

	if ( BAD( OW_model_identity( &identity, pn ) ) ) {
		return -ENOENT ;
	}
	RETURN_ERROR_IF_BAD( OW_sample( scratchpad, pn ) ) ;

	return OWQ_format_output_offset_and_size( (const ASCII *) scratchpad, _TERACOM_SCRATCHPAD_LENGTH, owq ) ;
}

/* User bytes do not depend on a conversion */
static ZERO_OR_ERROR FS_r_user(struct one_wire_query *owq)
{
	struct parsedname * pn = PN(owq) ;
	struct teracom_identity identity ;
	BYTE scratchpad[_TERACOM_SCRATCHPAD_LENGTH] ;

	if ( BAD( OW_model_identity( &identity, pn ) ) ) {
		return -ENOENT ;
	}
	RETURN_ERROR_IF_BAD( OW_r_scratchpad( scratchpad, pn ) ) ;

	return OWQ_format_output_offset_and_size( (const ASCII *) &scratchpad[_TERACOM_USER_OFFSET], _TERACOM_USER_LENGTH, owq ) ;
}

/* Revision 1.8 of the specification gave Write Scratchpad to the TSH202, TSH206,
 * TST200 and TSL200 only. Revision 1.13 names no sensors, so the write is tried
 * on any of them: a sensor that does not take it fails the read back. */
static ZERO_OR_ERROR FS_w_user(struct one_wire_query *owq)
{
	struct parsedname * pn = PN(owq) ;
	struct teracom_identity identity ;
	BYTE scratchpad[_TERACOM_SCRATCHPAD_LENGTH] ;
	BYTE user[_TERACOM_USER_LENGTH] ;
	size_t size = OWQ_size(owq) ;
	size_t offset = (size_t) OWQ_offset(owq) ;

	if ( BAD( OW_model_identity( &identity, pn ) ) ) {
		return -ENOENT ;
	}
	if ( offset > _TERACOM_USER_LENGTH || size > _TERACOM_USER_LENGTH - offset ) {
		return -EINVAL ;
	}
	if ( size == 0 ) {
		return 0 ;
	}

	// The sensor always takes both bytes: keep the one that is not being written.
	RETURN_ERROR_IF_BAD( OW_r_scratchpad( scratchpad, pn ) ) ;
	memcpy( user, &scratchpad[_TERACOM_USER_OFFSET], _TERACOM_USER_LENGTH ) ;
	memcpy( &user[offset], OWQ_buffer(owq), size ) ;

	// The EEPROM stands a limited number of writes and the master is told to
	// spare them (specification, 4.3.3): bytes that the sensor already holds
	// are not written again.
	if ( memcmp( user, &scratchpad[_TERACOM_USER_OFFSET], _TERACOM_USER_LENGTH ) == 0 ) {
		return 0 ;
	}

	return GB_to_Z_OR_E( OW_w_user( user, pn ) ) ;
}

/* Time allowed for a conversion, in milliseconds.
 * The specification is silent about it, so it can be set for each sensor.
 * The value is kept by owfs, not by the sensor, until the program ends. */
static ZERO_OR_ERROR FS_r_convert_time(struct one_wire_query *owq)
{
	struct teracom_identity identity ;

	if ( BAD( OW_model_identity( &identity, PN(owq) ) ) ) {
		return -ENOENT ;
	}

	OWQ_U(owq) = OW_convert_time( PN(owq) ) ;
	return 0 ;
}

static ZERO_OR_ERROR FS_w_convert_time(struct one_wire_query *owq)
{
	struct teracom_identity identity ;
	UINT msec = OWQ_U(owq) ;

	if ( BAD( OW_model_identity( &identity, PN(owq) ) ) ) {
		return -ENOENT ;
	}
	if ( msec > _TERACOM_CONVERT_MSEC_MAX ) {
		return -EINVAL ;
	}

	return GB_to_Z_OR_E( Cache_Add_SlaveSpecific( &msec, sizeof(UINT), SlaveSpecificTag(TCT), PN(owq) ) ) ;
}

/* Name that goes with the sub-family code: tells TSC200 AC from TSC200 DC */
static ZERO_OR_ERROR FS_r_device_type(struct one_wire_query *owq)
{
	struct teracom_identity identity ;
	enum teracom_model_number model ;
	const char * name = "unknown" ;

	if ( BAD( OW_model_identity( &identity, PN(owq) ) ) ) {
		return -ENOENT ;
	}
	model = Teracom_model_number( identity.sub_family ) ;
	if ( model != teracom_UNKNOWN ) {
		int c ;
		for ( c = 0 ; c < teracom_models[model].codes ; ++c ) {
			if ( teracom_models[model].code[c].sub_family == identity.sub_family ) {
				name = teracom_models[model].code[c].device_type ;
			}
		}
	}

	return OWQ_format_output_offset_and_size_z( name, owq ) ;
}

/* Format H.L (specification, 4.3.4) */
static ZERO_OR_ERROR FS_r_firmware(struct one_wire_query *owq)
{
	struct teracom_identity identity ;
	ASCII version[_TERACOM_FIRMWARE_LENGTH+1] ;

	if ( BAD( OW_model_identity( &identity, PN(owq) ) ) ) {
		return -ENOENT ;
	}

	UCLIBCLOCK ;
	snprintf( version, sizeof(version), "%d.%d", identity.firmware_high, identity.firmware_low ) ;
	UCLIBCUNLOCK ;

	return OWQ_format_output_offset_and_size_z( version, owq ) ;
}

static ZERO_OR_ERROR FS_r_sub_family(struct one_wire_query *owq)
{
	struct teracom_identity identity ;
	ASCII code[_TERACOM_SUB_FAMILY_LENGTH+1] ;

	if ( BAD( OW_model_identity( &identity, PN(owq) ) ) ) {
		return -ENOENT ;
	}

	UCLIBCLOCK ;
	snprintf( code, sizeof(code), "%.2X", identity.sub_family ) ;
	UCLIBCUNLOCK ;

	return OWQ_format_output_offset_and_size_z( code, owq ) ;
}

/* Is this a Teracom sensor, and which one?
 * The sensor is asked once, the answer is kept for as long as the program runs.
 * A device that stays silent is taken for a plain DS2401 and asked again only
 * after the "volatile" cache time, so a sensor that missed the request is found
 * soon. A damaged answer or a bus error is not remembered at all. */
static GOOD_OR_BAD OW_identity( struct teracom_identity * identity, const struct parsedname *pn )
{
	BYTE reg[_TERACOM_REGISTER_LENGTH] ;
	int i ;
	int all_ones = 1 ;
	int all_zeros = 1 ;

	if ( GOOD( Cache_Get_SlaveSpecific( identity, sizeof(struct teracom_identity), SlaveSpecificTag(TID), pn ) ) ) {
		return gbGOOD ;
	}
	if ( GOOD( Cache_Get_SlaveSpecific( NULL, 0, SlaveSpecificTag(TNO), pn ) ) ) {
		return gbBAD ;
	}

	if ( pn->selected_connection == NO_CONNECTION ) {
		return gbBAD ;
	}
	switch ( pn->selected_connection->Adapter ) {
		case adapter_fake:
		case adapter_tester:
		case adapter_mock:
			// simulated devices do not talk
			return gbBAD ;
		default:
			break ;
	}

	RETURN_BAD_IF_BAD( OW_r_functional_register( reg, pn ) ) ;

	for ( i = 0 ; i < _TERACOM_REGISTER_LENGTH ; ++i ) {
		if ( reg[i] != 0xFF ) {
			all_ones = 0 ;
		}
		if ( reg[i] != 0x00 ) {
			all_zeros = 0 ;
		}
	}
	if ( all_ones ) {
		// nobody answered
		Cache_Add_SlaveSpecific( NULL, 0, SlaveSpecificTag(TNO), pn ) ;
		return gbBAD ;
	}
	if ( all_zeros || CRC8( reg, _TERACOM_REGISTER_LENGTH ) != 0 ) {
		// line held low, or the answer was damaged
		LEVEL_DEBUG("Bad functional register from "SNformat, SNvar(pn->sn)) ;
		return gbBAD ;
	}

	identity->firmware_high = reg[0] ;
	identity->firmware_low = reg[1] ;
	identity->sub_family = reg[2] ;
	Cache_Add_SlaveSpecific( identity, sizeof(struct teracom_identity), SlaveSpecificTag(TID), pn ) ;
	return gbGOOD ;
}

/* Read functional register [93h]: 4 bytes, the last one is the CRC.
 * The CRC is left for the caller, who has to tell silence from a damaged answer. */
static GOOD_OR_BAD OW_r_functional_register( BYTE * data, const struct parsedname *pn )
{
	BYTE read_register[] = { _1W_TERACOM_READ_FUNCTIONAL_REGISTER, } ;
	struct transaction_log t[] = {
		TRXN_START,
		TRXN_WRITE1(read_register),
		TRXN_READ(data, _TERACOM_REGISTER_LENGTH),
		TRXN_END,
	};

	// a silent bus reads as ones
	memset( data, 0xFF, _TERACOM_REGISTER_LENGTH ) ;
	return BUS_transaction( t, pn ) ;
}

/* Conversion time of this sensor: the one that was set, or the default */
static UINT OW_convert_time( const struct parsedname *pn )
{
	UINT msec ;

	if ( BAD( Cache_Get_SlaveSpecific( &msec, sizeof(UINT), SlaveSpecificTag(TCT), pn ) ) ) {
		msec = _TERACOM_CONVERT_MSEC ;
	}
	return msec ;
}

/* Convert [44h]: a single conversion, the result goes to the scratchpad (specification, 4.3.1).
 * The bus is kept for this sensor until the conversion time is over. */
static GOOD_OR_BAD OW_convert( const struct parsedname *pn )
{
	BYTE convert[] = { _1W_TERACOM_CONVERT, } ;
	UINT msec = OW_convert_time( pn ) ;
	struct transaction_log t[] = {
		TRXN_START,
		TRXN_WRITE1(convert),
		TRXN_DELAY(msec),
		TRXN_END,
	};

	return BUS_transaction( t, pn ) ;
}

/* Read Scratchpad [BEh]: 9 bytes, the last one is the CRC, which is checked */
static GOOD_OR_BAD OW_r_scratchpad( BYTE * data, const struct parsedname *pn )
{
	BYTE read_scratchpad[] = { _1W_TERACOM_READ_SCRATCHPAD, } ;
	struct transaction_log t[] = {
		TRXN_START,
		TRXN_WRITE1(read_scratchpad),
		TRXN_READ(data, _TERACOM_SCRATCHPAD_LENGTH),
		TRXN_CRC8(data, _TERACOM_SCRATCHPAD_LENGTH),
		TRXN_END,
	};

	// a silent bus reads as ones, which fails the CRC
	memset( data, 0xFF, _TERACOM_SCRATCHPAD_LENGTH ) ;
	return BUS_transaction( t, pn ) ;
}

/* Scratchpad with a fresh measurement.
 * One conversion serves every value of the sensor: the sample is kept for the
 * "volatile" cache time, the values themselves are not cached.
 * A conversion started for the whole bus by writing /simultaneous/temperature
 * (Skip ROM, Convert -- specification, 4.2.4) is used instead of a conversion of our own. */
static GOOD_OR_BAD OW_sample( BYTE * scratchpad, const struct parsedname *pn )
{
	struct teracom_sample sample ;
	time_t simultaneous_age = 0 ;
	int simultaneous = 0 ;

	if ( ! IsUncachedDir(pn) ) {
		simultaneous = GOOD( Cache_Get_Simul_Time( SlaveSpecificTag(S_T), &simultaneous_age, pn ) ) ;

		if ( GOOD( Cache_Get_SlaveSpecific( &sample, sizeof(struct teracom_sample), SlaveSpecificTag(TSS), pn ) ) ) {
			// good unless a simultaneous conversion was started after the sample was taken
			if ( ! simultaneous || ( NOW_TIME - sample.taken < simultaneous_age ) ) {
				memcpy( scratchpad, sample.scratchpad, _TERACOM_SCRATCHPAD_LENGTH ) ;
				return gbGOOD ;
			}
		}
	}

	// Cache times are whole seconds, so allow one more second to be sure
	// that the full conversion time has passed since the simultaneous start.
	if ( ! simultaneous
		|| BAD( FS_Test_Simultaneous( SlaveSpecificTag(S_T), OW_convert_time( pn ) + 1000, pn ) ) ) {
		RETURN_BAD_IF_BAD( OW_convert( pn ) ) ;
	}
	RETURN_BAD_IF_BAD( OW_r_scratchpad( scratchpad, pn ) ) ;

	memset( &sample, 0, sizeof(struct teracom_sample) ) ;
	sample.taken = NOW_TIME ;
	memcpy( sample.scratchpad, scratchpad, _TERACOM_SCRATCHPAD_LENGTH ) ;
	Cache_Add_SlaveSpecific( &sample, sizeof(struct teracom_sample), SlaveSpecificTag(TSS), pn ) ;
	return gbGOOD ;
}

/* Write Scratchpad [4Eh]: the two user bytes, scratchpad bytes 4 and 5. Both
 * bytes go out before the next reset (what follows the command is described in
 * revision 1.8 of the specification only).
 * There is no Copy Scratchpad: the sensor stores the bytes in EEPROM by itself,
 * and the master holds a strong pull-up meanwhile (specification, 4.3.3). An
 * adapter that has no strong pull-up just waits.
 * The command carries no CRC, so the bytes are read back to see that they arrived. */
static GOOD_OR_BAD OW_w_user( const BYTE * user, const struct parsedname *pn )
{
	BYTE write_scratchpad[1+_TERACOM_USER_LENGTH] = { _1W_TERACOM_WRITE_SCRATCHPAD, user[0], user[1], } ;
	BYTE scratchpad[_TERACOM_SCRATCHPAD_LENGTH] ;
	struct transaction_log t[] = {
		TRXN_START,
		TRXN_WRITE2(write_scratchpad),
		TRXN_POWER(&write_scratchpad[2], _TERACOM_EEPROM_MSEC),	// the last byte, then the pull-up
		TRXN_END,
	};

	RETURN_BAD_IF_BAD( BUS_transaction( t, pn ) ) ;

	// the stored sample holds the old user bytes
	Cache_Del_Internal( SlaveSpecificTag(TSS), pn ) ;

	RETURN_BAD_IF_BAD( OW_r_scratchpad( scratchpad, pn ) ) ;
	if ( memcmp( &scratchpad[_TERACOM_USER_OFFSET], user, _TERACOM_USER_LENGTH ) != 0 ) {
		LEVEL_DEBUG("User bytes of "SNformat" do not read back as written", SNvar(pn->sn)) ;
		return gbBAD ;
	}
	return gbGOOD ;
}
