/**
  * @file JsonLiteral.hpp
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
#ifndef _TCAJSON_JSONLITERAL_HPP_
#define _TCAJSON_JSONLITERAL_HPP_

#include <locale>
#include <sstream>

#include "JsonType.hpp"


namespace tcajson {

/** The JsonLiteral class represents all JSON types that are
  * not a JsonObject or JsonArray. JsonString and JsonNumber
  * which are technically not defined as literals, extend this
  * class since they are similar in implementation with only strings
  * requiring some specialization.
 **/
template <typename T>
class JsonLiteral : public JsonType {

  public:

    JsonLiteral ( const T & val = T(), json_t  t = JSON_NULL )
        : JsonType(t),
          _value(val)
    {}

    JsonLiteral ( const JsonLiteral<T> & val )
        : JsonType(val),
          _value(val._value)
    {}

    virtual ~JsonLiteral() {}

    virtual JsonType*  clone() const { return new JsonLiteral<T>(*this); }


    JsonLiteral<T>&  operator=  ( const JsonLiteral<T> & val )
    {
        if ( this != &val ) {
            this->_value = val._value;
            this->_type  = val._type;
        }
        return *this;
    }

    bool operator== ( const JsonLiteral<T> & val ) const
    {
        return(_value == val._value);
    }

    operator T&() { return this->value(); }
    operator const T&() const { return this->value(); }

    T&       value()       { return this->_value; }
    const T& value() const { return this->_value; }


    virtual std::string toString ( bool /* asJson */ = true ) const
    {
        std::stringstream jstr;

        // JSON output must not depend on the global locale
        jstr.imbue(std::locale::classic());

        switch ( this->getType() ) {
            case JSON_NULL:
                jstr << "null";
                break;
            default:
                jstr << _value;
                break;
        }

        return jstr.str();
    }

  private:

    T    _value;
};


/** The JsonString class represents all of our JSON string objects.
  * Note that the default value for the toString() 'asJson' parameter
  * here is false.  Calling ::toString() directly on a JsonString
  * defaults the behavior to returning only the string value with no
  * quotes.  The toString() method of a JsonObject will explitly call
  * this method with 'asJson' as true to ensure that the resulting
  * output is properly formatted JSON.
 **/
class JsonString : public JsonLiteral<std::string> {
  public:
    JsonString ( const std::string & val = std::string(), json_t  t = JSON_STRING )
        : JsonLiteral<std::string>(val, t)
    {}

    virtual ~JsonString() {}

    virtual JsonType*  clone() const { return new JsonString(*this); }

    /** Returns the string value. When 'asJson' is true, the value is
      * escaped and quoted as a valid JSON string.
     **/
    virtual std::string  toString ( bool asJson = false ) const
    {
        if ( ! asJson )
            return this->value();

        std::string  jstr(1, TOKEN_STRING_SEPARATOR);
        jstr.append(JsonString::Escape(this->value()));
        jstr.push_back(TOKEN_STRING_SEPARATOR);

        return jstr;
    }

    /** Escapes the provided string per RFC 4627 (quotation mark, reverse
      * solidus and control characters). The result is not quoted.
     **/
    static std::string  Escape ( const std::string & str )
    {
        static const char hex[] = "0123456789abcdef";

        std::string  estr;
        std::string::const_iterator  sIter;

        estr.reserve(str.size());

        for ( sIter = str.begin(); sIter != str.end(); ++sIter )
        {
            unsigned char c = static_cast<unsigned char>(*sIter);

            switch ( c )
            {
                case '"':
                    estr.append("\\\"");
                    break;
                case '\\':
                    estr.append("\\\\");
                    break;
                case '\b':
                    estr.append("\\b");
                    break;
                case '\f':
                    estr.append("\\f");
                    break;
                case '\n':
                    estr.append("\\n");
                    break;
                case '\r':
                    estr.append("\\r");
                    break;
                case '\t':
                    estr.append("\\t");
                    break;
                default:
                    if ( c < 0x20 ) {
                        estr.append("\\u00");
                        estr.push_back(hex[c >> 4]);
                        estr.push_back(hex[c & 0x0F]);
                    } else {
                        estr.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }

        return estr;
    }
};


/**  The JsonNumber class represents a number as a double. We use a double as
  *  a catch all type that can support any number format, though
  *  specializations for JsonInteger and JsonLong allow for more specific types.
 **/
class JsonNumber : public JsonLiteral<double> {
  public:
    JsonNumber ( double val = 0.0, json_t t = JSON_NUMBER )
        : JsonLiteral<double>(val, t)
    {}
    virtual ~JsonNumber() {}

    virtual JsonType*    clone() const { return new JsonNumber(*this); }

    /** Returns the shortest representation that round-trips to
      * the same double. Non-finite values are written as null.
     **/
    virtual std::string  toString ( bool asJson = true ) const;
};


class JsonInteger : public JsonLiteral<int> {
  public:
    JsonInteger ( int val = 0, json_t t = JSON_NUMBER )
        : JsonLiteral<int>(val, t)
    {}
    virtual ~JsonInteger() {}

    virtual JsonType*  clone() const { return new JsonInteger(*this); }
};


class JsonLong : public JsonLiteral<long> {
  public:
    JsonLong ( long val = 0, json_t t = JSON_NUMBER )
        : JsonLiteral<long>(val, t)
    {}
    virtual ~JsonLong() {}

    virtual JsonType*  clone() const { return new JsonLong(*this); }
};


class JsonBoolean : public JsonLiteral<bool> {
  public:
    JsonBoolean ( bool val = false, json_t t = JSON_BOOLEAN )
        : JsonLiteral<bool>(val, t)
    {}
    virtual ~JsonBoolean() {}

    virtual JsonType*  clone() const { return new JsonBoolean(*this); }

    virtual std::string toString ( bool /* asJson */ = true ) const
    {
        std::string val = "false";
        if ( this->value() )
            val.assign("true");
        return val;
    }
};


} // namespace

#endif // _TCAJSON_JSONLITERAL_HPP_
