/**
  * @file JSON.cpp
  *
  * Copyright (c) 2012-2026 Timothy Charlton Arland <tcarland@gmail.com>
  *
  * @section LICENSE
  *
  * This file is part of tcajson.
  *
  * tcajson is free software: you can redistribute it and/or modify
  * it under the terms of the GNU Lesser General Public License as
  * published by the Free Software Foundation, either version 3 of
  * the License, or (at your option) any later version.
  *
  * tcajson is distributed in the hope that it will be useful,
  * but WITHOUT ANY WARRANTY; without even the implied warranty of
  * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  * GNU Lesser General Public License for more details.
  *
  * You should have received a copy of the GNU Lesser General Public
  * License along with tcajson.
  * If not, see <http://www.gnu.org/licenses/>.
**/
#define _TCAJSON_JSON_CPP_

#include <charconv>
#include <climits>
#include <cmath>
#include <locale>
#include <stdexcept>

#include "JSON.h"


namespace tcajson {

// ------------------------------------------------------------------------- //
// Internal helpers

namespace {

const std::istream::int_type  JSON_EOF = std::istream::traits_type::eof();


/** JSON insignificant whitespace per RFC 4627. Takes the int_type
  * returned by get()/peek() so EOF and high-bit chars are safe.
 **/
inline bool
IsSpace ( std::istream::int_type c )
{
    return ( c == ' ' || c == '\t' || c == '\n' || c == '\r' );
}

inline bool
IsDigit ( std::istream::int_type c )
{
    return ( c >= '0' && c <= '9' );
}

inline bool
IsAlpha ( std::istream::int_type c )
{
    return ( (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') );
}

inline void
SkipSpace ( std::istream & buf )
{
    while ( IsSpace(buf.peek()) )
        buf.get();
}


/** Reads exactly four hex digits from the stream into 'cp'. */
bool
ReadHex4 ( std::istream & buf, unsigned int & cp )
{
    cp = 0;

    for ( int i = 0; i < 4; ++i )
    {
        std::istream::int_type c = buf.get();

        cp <<= 4;

        if ( c >= '0' && c <= '9' )
            cp |= static_cast<unsigned int>(c - '0');
        else if ( c >= 'a' && c <= 'f' )
            cp |= static_cast<unsigned int>(c - 'a' + 10);
        else if ( c >= 'A' && c <= 'F' )
            cp |= static_cast<unsigned int>(c - 'A' + 10);
        else
            return false;
    }

    return true;
}


/** Appends the given unicode code point to 'str' as UTF-8. */
void
AppendUtf8 ( std::string & str, unsigned int cp )
{
    if ( cp < 0x80 ) {
        str.push_back(static_cast<char>(cp));
    } else if ( cp < 0x800 ) {
        str.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        str.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if ( cp < 0x10000 ) {
        str.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        str.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        str.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        str.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        str.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        str.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        str.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}


/** Parses the remainder of a '\uXXXX' escape (the '\u' has already
  * been consumed), including UTF-16 surrogate pairs, and appends
  * the result to 'str' as UTF-8. Unpaired surrogates are rejected.
 **/
bool
ParseUnicodeEscape ( std::istream & buf, std::string & str )
{
    unsigned int  cp, lo;

    if ( ! ReadHex4(buf, cp) )
        return false;

    if ( cp >= 0xD800 && cp <= 0xDBFF )
    {
        if ( buf.get() != '\\' || buf.get() != 'u' )
            return false;
        if ( ! ReadHex4(buf, lo) || lo < 0xDC00 || lo > 0xDFFF )
            return false;
        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
    }
    else if ( cp >= 0xDC00 && cp <= 0xDFFF )
    {
        return false;
    }

    AppendUtf8(str, cp);

    return true;
}


/** Increments the parser nesting depth for the lifetime of the guard,
  * ensuring the depth is restored on every return path.
 **/
class DepthGuard {
  public:
    explicit DepthGuard ( size_t & depth ) : _depth(depth) { ++_depth; }
    ~DepthGuard() { --_depth; }

  private:
    DepthGuard ( const DepthGuard & );
    DepthGuard& operator= ( const DepthGuard & );

    size_t & _depth;
};

} // namespace (anonymous)

// ------------------------------------------------------------------------- //

std::ostream&
operator<< ( std::ostream & strm, const JsonObject & obj )
{
    strm << obj.toString();
    return strm;
}

std::ostream&
operator<< ( std::ostream & strm, const JsonArray & ary )
{
    strm << ary.toString();
    return strm;
}

std::ostream&
operator<< ( std::ostream & strm, const JsonType & val )
{
    strm << val.toString(true);
    return strm;
}

std::ostream&
operator<< ( std::ostream & strm, const JsonNumber & val )
{
    strm << val.toString();
    return strm;
}

std::ostream&
operator<< ( std::ostream & strm, const JsonBoolean & val )
{
    strm << val.toString();
    return strm;
}

std::ostream&
operator<< ( std::ostream & strm, const JsonString & str )
{
    strm << str.toString(true);
    return strm;
}

// ------------------------------------------------------------------------- //

namespace {

/** Limit on zero padding when expanding a negative scale (1e3 -> 1000). */
const size_t  MAX_DECIMAL_DIGITS = 4096;

/** Exponents are clamped to this magnitude while parsing. */
const long long  MAX_EXPONENT = 1000000000LL;


/** Validates text against the RFC 8259 number grammar:
  * -? ( 0 | [1-9][0-9]* ) ( . [0-9]+ )? ( [eE] [+-]? [0-9]+ )?
 **/
bool
IsValidNumber ( const std::string & s )
{
    size_t  i = 0;
    size_t  n = s.size();

    if ( i < n && s[i] == '-' )
        ++i;

    if ( i < n && s[i] == '0' ) {
        ++i;
    } else if ( i < n && s[i] >= '1' && s[i] <= '9' ) {
        while ( i < n && IsDigit(s[i]) )
            ++i;
    } else {
        return false;
    }

    if ( i < n && s[i] == '.' ) {
        ++i;
        if ( i >= n || ! IsDigit(s[i]) )
            return false;
        while ( i < n && IsDigit(s[i]) )
            ++i;
    }

    if ( i < n && ( s[i] == 'e' || s[i] == 'E' ) ) {
        ++i;
        if ( i < n && ( s[i] == '+' || s[i] == '-' ) )
            ++i;
        if ( i >= n || ! IsDigit(s[i]) )
            return false;
        while ( i < n && IsDigit(s[i]) )
            ++i;
    }

    return ( i == n );
}


/** Splits validated number text into sign, unscaled digits (no leading
  * zeros, "0" for zero) and a signed scale where the value is
  * digits * 10^-scale.
 **/
void
SplitNumber ( const std::string & s, bool & neg, std::string & digits, long long & scale )
{
    size_t       i = 0;
    size_t       n = s.size();
    size_t       fraclen = 0;
    long long    exp = 0;
    bool         expneg = false;

    neg = false;
    digits.clear();

    if ( s[i] == '-' ) {
        neg = true;
        ++i;
    }

    for ( ; i < n && IsDigit(s[i]); ++i )
        digits.push_back(s[i]);

    if ( i < n && s[i] == '.' ) {
        for ( ++i; i < n && IsDigit(s[i]); ++i, ++fraclen )
            digits.push_back(s[i]);
    }

    if ( i < n && ( s[i] == 'e' || s[i] == 'E' ) )
    {
        ++i;
        if ( s[i] == '+' || s[i] == '-' ) {
            expneg = ( s[i] == '-' );
            ++i;
        }
        for ( ; i < n; ++i ) {
            if ( exp < MAX_EXPONENT )
                exp = exp * 10 + ( s[i] - '0' );
        }
        if ( exp > MAX_EXPONENT )
            exp = MAX_EXPONENT;
        if ( expneg )
            exp = -exp;
    }

    size_t  first = digits.find_first_not_of('0');

    if ( first == std::string::npos )
        digits.assign("0");
    else
        digits.erase(0, first);

    scale = static_cast<long long>(fraclen) - exp;
}


/** Reduces the number to an exact non-negative integer magnitude.
  * Fails if it is fractional or does not fit in 64 bits.
 **/
bool
IntegerMagnitude ( const std::string & text, bool & neg, uint64_t & mag )
{
    std::string  digits;
    long long    scale = 0;

    SplitNumber(text, neg, digits, scale);

    if ( digits == "0" ) {
        mag = 0;
        return true;
    }

    while ( scale > 0 && digits.size() > 1 && digits[digits.size() - 1] == '0' ) {
        digits.erase(digits.size() - 1);
        --scale;
    }

    if ( scale > 0 )
        return false;

    if ( scale < 0 ) {
        if ( -scale > 20 || digits.size() + static_cast<size_t>(-scale) > 20 )
            return false;
        digits.append(static_cast<size_t>(-scale), '0');
    }

    const uint64_t  maxv = UINT64_MAX;
    uint64_t        v = 0;

    for ( size_t i = 0; i < digits.size(); ++i )
    {
        uint64_t  d = static_cast<uint64_t>(digits[i] - '0');
        if ( v > ( maxv - d ) / 10 )
            return false;
        v = v * 10 + d;
    }

    mag = v;

    return true;
}


template <typename T>
std::string
IntegerText ( T val )
{
    return std::to_string(val);
}

} // anonymous


JsonNumber::JsonNumber ( double val, json_t t )
    : JsonType(t),
      _text("0")
{
    if ( ! std::isfinite(val) ) {
        // JSON has no representation for NaN or Infinity
        _type = JSON_NULL;
        return;
    }

    char  nstr[32];
    std::to_chars_result  res = std::to_chars(nstr, nstr + sizeof(nstr), val);

    _text.assign(nstr, res.ptr);
}

JsonNumber::JsonNumber ( int val, json_t t )
    : JsonType(t), _text(IntegerText(val))
{}

JsonNumber::JsonNumber ( unsigned int val, json_t t )
    : JsonType(t), _text(IntegerText(val))
{}

JsonNumber::JsonNumber ( long val, json_t t )
    : JsonType(t), _text(IntegerText(val))
{}

JsonNumber::JsonNumber ( unsigned long val, json_t t )
    : JsonType(t), _text(IntegerText(val))
{}

JsonNumber::JsonNumber ( long long val, json_t t )
    : JsonType(t), _text(IntegerText(val))
{}

JsonNumber::JsonNumber ( unsigned long long val, json_t t )
    : JsonType(t), _text(IntegerText(val))
{}

JsonNumber::JsonNumber ( const std::string & text )
    : JsonType(JSON_NUMBER),
      _text("0")
{
    if ( ! this->setText(text) )
        throw std::invalid_argument("invalid JSON number: " + text);
}


bool
JsonNumber::setText ( const std::string & text )
{
    if ( ! IsValidNumber(text) )
        return false;

    _text = text;
    _type = JSON_NUMBER;

    return true;
}


bool
JsonNumber::asUInt64 ( uint64_t & out ) const
{
    bool      neg = false;
    uint64_t  mag = 0;

    if ( this->getType() != JSON_NUMBER || ! IntegerMagnitude(_text, neg, mag) )
        return false;
    if ( neg && mag != 0 )
        return false;

    out = mag;

    return true;
}


bool
JsonNumber::asInt64 ( int64_t & out ) const
{
    const uint64_t  limit = static_cast<uint64_t>(INT64_MAX);
    bool            neg = false;
    uint64_t        mag = 0;

    if ( this->getType() != JSON_NUMBER || ! IntegerMagnitude(_text, neg, mag) )
        return false;

    if ( neg ) {
        if ( mag > limit + 1 )
            return false;
        out = ( mag == limit + 1 ) ? INT64_MIN : -static_cast<int64_t>(mag);
    } else {
        if ( mag > limit )
            return false;
        out = static_cast<int64_t>(mag);
    }

    return true;
}


bool
JsonNumber::decimal ( JsonDecimal & out ) const
{
    bool         neg = false;
    std::string  digits;
    long long    scale = 0;

    if ( this->getType() != JSON_NUMBER )
        return false;

    SplitNumber(_text, neg, digits, scale);

    if ( digits == "0" ) {
        // zero keeps its written scale where it is representable
        if ( scale < 0 )
            scale = 0;
    } else if ( scale < 0 ) {
        if ( -scale > static_cast<long long>(MAX_DECIMAL_DIGITS) ||
             digits.size() + static_cast<size_t>(-scale) > MAX_DECIMAL_DIGITS )
            return false;
        digits.append(static_cast<size_t>(-scale), '0');
        scale = 0;
    }

    if ( scale > INT_MAX )
        return false;

    out.negative = neg;
    out.digits   = digits;
    out.scale    = static_cast<int>(scale);

    return true;
}


bool
JsonNumber::asDouble ( double & out ) const
{
    if ( this->getType() != JSON_NUMBER )
        return false;

    // convert with the classic locale, independent of the global locale
    std::istringstream  nstrm(_text);
    double              val = 0.0;

    nstrm.imbue(std::locale::classic());
    nstrm >> val;

    if ( nstrm.fail() || ! std::isfinite(val) )
        return false;

    out = val;

    return true;
}


double
JsonNumber::value() const
{
    double  val = 0.0;

    if ( ! this->asDouble(val) )
        return 0.0;

    return val;
}


bool
JsonNumber::operator== ( const JsonNumber & rhs ) const
{
    if ( this->getType() != rhs.getType() )
        return false;
    if ( this->getType() != JSON_NUMBER )
        return true;

    bool         lneg, rneg;
    std::string  ldig, rdig;
    long long    lscale, rscale;

    SplitNumber(_text, lneg, ldig, lscale);
    SplitNumber(rhs._text, rneg, rdig, rscale);

    if ( ldig == "0" && rdig == "0" )
        return true;

    // normalize away trailing zeros so 1.50 == 1.5 == 15e-1
    while ( ldig.size() > 1 && ldig[ldig.size() - 1] == '0' ) {
        ldig.erase(ldig.size() - 1);
        --lscale;
    }
    while ( rdig.size() > 1 && rdig[rdig.size() - 1] == '0' ) {
        rdig.erase(rdig.size() - 1);
        --rscale;
    }

    return ( lneg == rneg && lscale == rscale && ldig == rdig );
}


/** Returns the exact number text. */
std::string
JsonNumber::toString ( bool /* asJson */ ) const
{
    if ( this->getType() == JSON_NULL )
        return std::string("null");

    return _text;
}

// ------------------------------------------------------------------------- //

/**  Constructor for the JSON parser class. If a non-empty string
  *  is provided, the constructor will attempt to parse the string
  *  and potentially throw an exception if the string contains
  *  invalid JSON.
 **/
JSON::JSON ( const std::string & str, size_t maxdepth )
    : _roottype(JSON_OBJECT),
      _errpos(0),
      _errlen(TCAJSON_ERRSTRLEN),
      _maxdepth(maxdepth),
      _depth(0)
{
    if ( ! str.empty() && ! this->parse(str) )
        throw ( std::runtime_error("Error parsing string to json") );
}


/**  Constructs a JSON document by parsing the provided input stream.
  *  Throws a runtime_error if the stream does not contain valid JSON.
 **/
JSON::JSON ( std::istream & buf, size_t maxdepth )
    : _roottype(JSON_OBJECT),
      _errpos(0),
      _errlen(TCAJSON_ERRSTRLEN),
      _maxdepth(maxdepth),
      _depth(0)
{
    if ( ! this->parse(buf) )
        throw ( std::runtime_error("Error parsing stream to json") );
}


/** Construct a new JSON Document using the provided JsonObject
  * as the root JsonObject.
 **/
JSON::JSON ( const JsonObject & jobj )
    : _root(jobj),
      _roottype(JSON_OBJECT),
      _errpos(0),
      _errlen(TCAJSON_ERRSTRLEN),
      _maxdepth(TCAJSON_MAXDEPTH),
      _depth(0)
{}


/** Construct a new JSON Document using the provided JsonArray
  * as the root JsonArray.
 **/
JSON::JSON ( const JsonArray & jary )
    : _rootary(jary),
      _roottype(JSON_ARRAY),
      _errpos(0),
      _errlen(TCAJSON_ERRSTRLEN),
      _maxdepth(TCAJSON_MAXDEPTH),
      _depth(0)
{}


/**  The JSON copy constructor */
JSON::JSON ( const JSON & json )
    : _roottype(JSON_OBJECT),
      _errpos(0),
      _errlen(TCAJSON_ERRSTRLEN),
      _maxdepth(TCAJSON_MAXDEPTH),
      _depth(0)
{
    *this = json;
}


/**  JSON destructor */
JSON::~JSON()
{}

// ------------------------------------------------------------------------- //

/** Assignment operator */
JSON&
JSON::operator= ( const JSON & json )
{
    if ( this != &json ) {
        this->_root     = json._root;
        this->_rootary  = json._rootary;
        this->_roottype = json._roottype;
        this->_errpos   = json._errpos;
        this->_errlen   = json._errlen;
        this->_errstr   = json._errstr;
        this->_maxdepth = json._maxdepth;
    }

    return *this;
}

// ------------------------------------------------------------------------- //

/** Erases the current JSON document, clearing this object and
  * resetting the root type to JSON_OBJECT.
 **/
void
JSON::clear()
{
    this->_root.clear();
    this->_rootary.clear();
    this->_roottype = JSON_OBJECT;
}


/** Returns true if the root object (or array) has no items */
bool
JSON::empty() const
{
    if ( _roottype == JSON_ARRAY )
        return _rootary.empty();
    return _root.empty();
}

// ------------------------------------------------------------------------- //

/** Parses the given string as a JSON document. Returns a boolean
  * indicating whether the parsing of the string was successful.
  * The string must contain exactly one object or array, optionally
  * surrounded by whitespace and preceded by a UTF-8 byte order mark.
  * The root type is given by getRootType() and the document can be
  * retrieved via getJSON() or getArray().
  * Set clear to false to not clear the current document and
  * essentially add the provided json string to it. Merging requires
  * the same root type. Duplicate keys are treated as a parse error.
 **/
bool
JSON::parse ( const std::string & str, bool clear )
{
    std::istringstream  buf(str);

    if ( ! this->parseDocument(buf, clear) )
        return false;

    SkipSpace(buf);

    if ( buf.peek() != JSON_EOF ) {
        this->setError(buf);  // trailing characters
        return false;
    }

    return true;
}

/** Parses a single JSON document from the given input stream. Returns
  * a boolean indicating whether the parsing was successful. Leading
  * whitespace (and a UTF-8 byte order mark) is skipped, and the stream
  * is left positioned immediately after the document, allowing
  * consecutive documents to be read from the same stream.
  * Set clear to false to not clear the current document and
  * essentially add the provided json stream to it. Merging requires
  * the same root type. Duplicate keys are treated as a parse error.
 **/
bool
JSON::parse ( std::istream & buf, bool clear )
{
    return this->parseDocument(buf, clear);
}


/** Internal method for parsing a document root of either an object
  * or an array from the input stream.
 **/
bool
JSON::parseDocument ( std::istream & buf, bool clear )
{
    std::istream::int_type  c;
    json_t                  t;

    this->resetError();

    if ( clear )
        this->clear();

    // skip an optional UTF-8 byte order mark
    if ( buf.peek() == 0xEF )
    {
        buf.get();
        if ( buf.get() != 0xBB || buf.get() != 0xBF ) {
            this->setError(buf);
            return false;
        }
    }

    SkipSpace(buf);
    c = buf.peek();

    if ( c == TOKEN_OBJECT_BEGIN ) {
        t = JSON_OBJECT;
    } else if ( c == TOKEN_ARRAY_BEGIN ) {
        t = JSON_ARRAY;
    } else {
        this->setError(buf);
        return false;
    }

    if ( t != _roottype )
    {
        if ( ! this->empty() ) {
            this->setError(buf);  // cannot merge an object and an array
            return false;
        }
        this->clear();
        _roottype = t;
    }

    if ( t == JSON_ARRAY )
        return this->parseArray(buf, _rootary);

    return this->parseObject(buf, _root);
}

// ------------------------------------------------------------------------- //

/** Internal method for parsing the next JSON value from the input
  * stream. Returns a new heap-allocated item owned by the caller,
  * or nullptr on a parse error.
 **/
JsonType*
JSON::parseValue ( std::istream & buf )
{
    JsonType * item = nullptr;
    bool       p    = false;

    switch ( JSON::ParseValueType(buf) )
    {
        case JSON_OBJECT:
        {
            JsonObject * obj = new JsonObject();
            item = obj;
            p    = this->parseObject(buf, *obj);
            break;
        }
        case JSON_ARRAY:
        {
            JsonArray * ary = new JsonArray();
            item = ary;
            p    = this->parseArray(buf, *ary);
            break;
        }
        case JSON_NUMBER:
        {
            JsonNumber * num = new JsonNumber();
            item = num;
            p    = this->parseNumber(buf, *num);
            break;
        }
        case JSON_STRING:
        {
            JsonString * str = new JsonString();
            item = str;
            p    = this->parseString(buf, *str);
            break;
        }
        case JSON_BOOLEAN:
        {
            JsonBoolean * b = new JsonBoolean();
            item = b;
            p    = this->parseBoolean(buf, *b);
            break;
        }
        case JSON_NULL:
        default:
            item = new JsonType(JSON_NULL);
            p    = this->parseLiteral(buf, *item);
            break;
    }

    if ( ! p ) {
        delete item;
        return nullptr;
    }

    return item;
}


/** Internal method for parsing the input stream for a JsonObject.
  * This method is used to recursively parse any and all objects
  * within the JSON document.
 **/
bool
JSON::parseObject ( std::istream & buf, JsonObject & obj )
{
    JsonString              jkey;
    JsonType              * item = nullptr;
    std::istream::int_type  c;

    SkipSpace(buf);

    if ( buf.get() != TOKEN_OBJECT_BEGIN ) {
        this->setError(buf);
        return false;
    }

    DepthGuard  guard(_depth);

    if ( _depth > _maxdepth ) {
        this->setError(buf);  // maximum nesting depth exceeded
        return false;
    }

    SkipSpace(buf);

    if ( buf.peek() == TOKEN_OBJECT_END ) {
        buf.get();
        return true;
    }

    while ( true )
    {
        if ( ! this->parseString(buf, jkey) )
            return false;

        if ( obj.exists(jkey.value()) ) {
            this->setError(buf);  // duplicate key
            return false;
        }

        if ( ! this->parseAssign(buf) )
            return false;

        if ( (item = this->parseValue(buf)) == nullptr )
            return false;

        obj.insert(jkey.value(), item);

        SkipSpace(buf);
        c = buf.get();

        if ( c == TOKEN_OBJECT_END )
            break;

        if ( c != TOKEN_VALUE_SEPARATOR ) {
            this->setError(buf);
            return false;
        }
    }

    return true;
}


/** Recursive method for parsing the JSON Array type from the
  *  given input stream.
 **/
bool
JSON::parseArray ( std::istream & buf, JsonArray & ary )
{
    JsonType              * item = nullptr;
    std::istream::int_type  c;

    SkipSpace(buf);

    if ( buf.get() != TOKEN_ARRAY_BEGIN ) {
        this->setError(buf);
        return false;
    }

    DepthGuard  guard(_depth);

    if ( _depth > _maxdepth ) {
        this->setError(buf);  // maximum nesting depth exceeded
        return false;
    }

    SkipSpace(buf);

    if ( buf.peek() == TOKEN_ARRAY_END ) {
        buf.get();
        return true;
    }

    while ( true )
    {
        if ( (item = this->parseValue(buf)) == nullptr )
            return false;

        ary.insert(item);

        SkipSpace(buf);
        c = buf.get();

        if ( c == TOKEN_ARRAY_END )
            break;

        if ( c != TOKEN_VALUE_SEPARATOR ) {
            this->setError(buf);
            return false;
        }
    }

    return true;
}


/** Private method for parsing a JSON String type. Unescaped control
  * characters (U+0000 through U+001F) are rejected per RFC 4627.
 **/
bool
JSON::parseString ( std::istream & buf, JsonString & str )
{
    std::istream::int_type  c;
    std::string             sstr;

    SkipSpace(buf);

    if ( buf.get() != TOKEN_STRING_SEPARATOR ) {
        this->setError(buf);
        return false;
    }

    while ( (c = buf.get()) != JSON_EOF )
    {
        if ( c == TOKEN_STRING_SEPARATOR ) {
            str = JsonString(sstr, JSON_STRING);
            return true;
        }

        // RFC 4627: control characters must be escaped within strings
        if ( c < 0x20 ) {
            this->setError(buf);
            return false;
        }

        if ( c != '\\' ) {
            sstr.push_back(static_cast<char>(c));
            continue;
        }

        c = buf.get();

        switch ( c )
        {
            case '"':
            case '/':
            case '\\':
                sstr.push_back(static_cast<char>(c));
                break;
            case 'b':
                sstr.push_back('\b');
                break;
            case 'f':
                sstr.push_back('\f');
                break;
            case 'n':
                sstr.push_back('\n');
                break;
            case 'r':
                sstr.push_back('\r');
                break;
            case 't':
                sstr.push_back('\t');
                break;
            case 'u':
                if ( ! ParseUnicodeEscape(buf, sstr) ) {
                    this->setError(buf);
                    return false;
                }
                break;
            default:   // invalid escape
                this->setError(buf);
                return false;
        }
    }

    // unterminated string
    this->setError(buf);

    return false;
}


/** Private method for parsing a JSON Number type per the RFC 4627
  * grammar: -? ( 0 | [1-9][0-9]* ) ( . [0-9]+ )? ( [eE] [+-]? [0-9]+ )?
 **/
bool
JSON::parseNumber ( std::istream & buf, JsonNumber & num )
{
    std::string  numstr;

    SkipSpace(buf);

    if ( buf.peek() == '-' )
        numstr.push_back(static_cast<char>(buf.get()));

    if ( buf.peek() == '0' ) {
        numstr.push_back(static_cast<char>(buf.get()));
    } else if ( IsDigit(buf.peek()) ) {
        while ( IsDigit(buf.peek()) )
            numstr.push_back(static_cast<char>(buf.get()));
    } else {
        this->setError(buf);
        return false;
    }

    if ( buf.peek() == '.' )
    {
        numstr.push_back(static_cast<char>(buf.get()));
        if ( ! IsDigit(buf.peek()) ) {
            this->setError(buf);
            return false;
        }
        while ( IsDigit(buf.peek()) )
            numstr.push_back(static_cast<char>(buf.get()));
    }

    if ( buf.peek() == 'e' || buf.peek() == 'E' )
    {
        numstr.push_back(static_cast<char>(buf.get()));
        if ( buf.peek() == '+' || buf.peek() == '-' )
            numstr.push_back(static_cast<char>(buf.get()));
        if ( ! IsDigit(buf.peek()) ) {
            this->setError(buf);
            return false;
        }
        while ( IsDigit(buf.peek()) )
            numstr.push_back(static_cast<char>(buf.get()));
    }

    // the exact text is kept; no conversion (and no precision loss) here
    if ( ! num.setText(numstr) ) {
        this->setError(buf);
        return false;
    }

    return true;
}


/** Private method for parsing a JSON Boolean literal type */
bool
JSON::parseBoolean ( std::istream & buf, JsonBoolean & b )
{
    std::string  token;

    SkipSpace(buf);

    while ( IsAlpha(buf.peek()) )
        token.push_back(static_cast<char>(buf.get()));

    if ( token.compare("true") == 0 ) {
        b = JsonBoolean(true, JSON_BOOLEAN);
        return true;
    }

    if ( token.compare("false") == 0 ) {
        b = JsonBoolean(false, JSON_BOOLEAN);
        return true;
    }

    this->setError(buf);

    return false;
}


/** Private method for parsing a JSON Literal */
bool
JSON::parseLiteral ( std::istream & buf, JsonType & item )
{
    std::string  token;

    SkipSpace(buf);

    while ( IsAlpha(buf.peek()) )
        token.push_back(static_cast<char>(buf.get()));

    if ( item.getType() == JSON_NULL && token.compare("null") == 0 )
        return true;

    this->setError(buf);

    return false;
}


/** Private method for parsing the JSON name assignment operator.
  * Retrieves the name separator token from the stream
  * and return true if the character is in fact the correct
  * seperator.
 **/
bool
JSON::parseAssign ( std::istream & buf )
{
    SkipSpace(buf);

    if ( buf.get() == TOKEN_NAME_SEPARATOR )
        return true;

    this->setError(buf);

    return false;
}


/**  Static function to determine whether the next character in the input
  *  stream is a valid JSON value or end separator.
 **/
bool
JSON::IsSeparator ( std::istream & buf )
{
    std::istream::int_type c = buf.peek();

    if ( c == TOKEN_VALUE_SEPARATOR || c == TOKEN_ARRAY_END || c == TOKEN_OBJECT_END )
        return true;

    return false;
}


/**  Method for determining the value type of the upcoming value
  *  in the input stream.
 **/
json_t
JSON::ParseValueType ( std::istream & buf )
{
    json_t  t;

    SkipSpace(buf);

    switch ( buf.peek() )
    {
        case TOKEN_ARRAY_BEGIN:
            t = JSON_ARRAY;
            break;
        case TOKEN_OBJECT_BEGIN:
            t = JSON_OBJECT;
            break;
        case TOKEN_STRING_SEPARATOR:
            t = JSON_STRING;
            break;
        case '-':
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
            t = JSON_NUMBER;
            break;
        case 't':
            t = JSON_BOOLEAN;
            break;
        case 'f':
            t = JSON_BOOLEAN;
            break;
        case 'n':
        default:
            t = JSON_NULL;
            break;
    }

    return t;
}


/** Sets the error string, recording the position within the stream
  * where the parse error occurred along with the surrounding text.
  * The stream position and state flags are restored afterwards, so
  * the caller's stream is left at the point of the error.
 **/
void
JSON::setError ( std::istream & buf )
{
    const std::streamoff    back  = 5;
    std::ios::iostate       state = buf.rdstate();
    std::ios::pos_type      pos, start;
    std::istream::int_type  c;
    std::streamoff          len;

    _errpos = 0;
    _errstr.clear();

    // a read at EOF leaves eof/fail set, which makes tellg() fail
    buf.clear();
    pos = buf.tellg();

    if ( pos == std::ios::pos_type(-1) ) {  // non-seekable stream
        buf.setstate(state);
        return;
    }

    _errpos = pos;
    start   = ( pos < std::ios::pos_type(back) ) ? std::ios::pos_type(0) : pos - back;
    len     = (pos - start) + static_cast<std::streamoff>(_errlen);

    buf.seekg(start);

    while ( static_cast<std::streamoff>(_errstr.size()) < len
            && (c = buf.get()) != JSON_EOF )
        _errstr.push_back(static_cast<char>(c));

    buf.clear();
    buf.seekg(pos);
    buf.setstate(state);
}


/** Resets the error state prior to a new parse */
void
JSON::resetError()
{
    _errpos = 0;
    _errstr.clear();
}


/** Returns the index position within the json string where
  * the parse error occured.
 **/
size_t
JSON::getErrorPos() const
{
    return _errpos;
}


/** Returns a string that represents the current error state */
std::string
JSON::getErrorStr() const
{
    return _errstr;
}


/** Static function for converting the JSON type value to a string. */
std::string
JSON::TypeToString ( json_t t )
{
    std::string name;

    switch ( t ) {
        case JSON_OBJECT:
            name.assign("JSON Object");
            break;
        case JSON_ARRAY:
            name.assign("JSON Array");
            break;
        case JSON_NUMBER:
            name.assign("JSON Number");
            break;
        case JSON_STRING:
            name.assign("JSON String");
            break;
        case JSON_BOOLEAN:
            name.assign("JSON Boolean");
            break;
        case JSON_NULL:
            name.assign("JSON Null");
            break;
        default:
            break;
    }

    return name;
}


/**  Converts the provided JsonType to a readable string. Note that
  *  by default all items are formatted as JSON, so strings are
  *  returned in quotes. Set the 'asJson' boolean to false to obtain
  *  bare strings with no quotes.
 **/
std::string
JSON::ToString ( const JsonType * item, bool asJson )
{
    if ( item == nullptr )
        return std::string("null");

    return item->toString(asJson);
}


/**  Returns a string of the tcajson library version */
std::string
JSON::Version()
{
    std::string ver = "tcajson ";
    ver.append(TCAJSON_VERSION);
    return ver;
}


/** Static method for validating the given character is a valid
  * input character. This includes checking for unicode chars
 **/
bool
JSON::IsValidChar ( char c )
{
    if ( (c >= 'A' && c <= 'Z') || ( c >= 'a' && c <= 'z') ||
         ((unsigned char) c >= 0xC0) )
        return true;
    return false;
}


} // namespace

// _TCAJSON_JSON_CPP_
