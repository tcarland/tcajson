/**  jsonregress.cpp
  *
  *  Assertion based regression tests for tcajson parser and DOM fixes.
  *  Exits non-zero if any check fails.
 **/
#include <string>
#include <iostream>
#include <sstream>
#include <fstream>
#include <stdexcept>
#include <locale>

#include "JSON.h"
using namespace tcajson;


static int  Failures = 0;
static int  Checks   = 0;

#define CHECK(expr)                                                     \
    do {                                                                \
        ++Checks;                                                       \
        if ( ! (expr) ) {                                               \
            ++Failures;                                                 \
            std::cout << "FAIL " << __FILE__ << ":" << __LINE__         \
                      << ": " #expr << std::endl;                       \
        }                                                               \
    } while (0)


/** A JsonType that tracks the number of live instances, used to
  * verify container ownership (deletes on clear/erase/assign).
 **/
class Tracked : public JsonType {
  public:
    static int  Live;

    Tracked() : JsonType(JSON_NULL) { ++Live; }
    Tracked ( const Tracked & t ) : JsonType(t) { ++Live; }
    virtual ~Tracked() { --Live; }

    virtual JsonType* clone() const { return new Tracked(*this); }
};

int Tracked::Live = 0;


static bool
parses ( const std::string & str )
{
    JSON j;
    return j.parse(str);
}

// ------------------------------------------------------------------------- //

static void
testTruncatedInput()
{
    // previously hung forever in JSON::setError()
    CHECK( ! parses("{\"a\":1") );
    CHECK( ! parses("{\"a\":1,") );
    CHECK( ! parses("{\"a\"") );
    CHECK( ! parses("{\"a\":") );
    CHECK( ! parses("{\"a\":\"abc") );
    CHECK( ! parses("{\"a\":[1,2") );
    CHECK( ! parses("{") );

    std::ifstream  missing("/nonexistent/tcajson/file.json");
    JSON           j;
    CHECK( ! j.parse(missing) );
}


static void
testStreamConstructor()
{
    std::istringstream  good("  {\"a\" : [1, 2]}");
    JSON  j(good);
    CHECK( j.json().size() == 1 );

    std::istringstream  bad("{\"a\":}");
    bool  thrown = false;
    try {
        JSON  k(bad);
    } catch ( std::runtime_error & ) {
        thrown = true;
    }
    CHECK( thrown );
}


static void
testDeepCopy()
{
    JsonObject  obj;
    JsonArray * ary = new JsonArray();

    obj.insert("i", new JsonInteger(42));
    obj.insert("l", new JsonLong(1234567890123L));
    obj.insert("a", ary);
    ary->insert(new JsonInteger(7));
    ary->insert(new JsonBoolean(true));

    JsonObject  cpy(obj);
    CHECK( cpy.toString() == obj.toString() );
    CHECK( static_cast<JsonInteger*>(cpy["i"])->value() == 42 );
    CHECK( static_cast<JsonLong*>(cpy["l"])->value() == 1234567890123L );
    CHECK( cpy["a"] != obj["a"] );

    JSON  doc(obj);
    JSON  doc2(doc);
    CHECK( doc2.json().toString() == obj.toString() );
}


static void
testOwnership()
{
    Tracked::Live = 0;
    {
        JsonObject  a, b;
        a.insert("x", new Tracked());
        b.insert("y", new Tracked());
        b.insert("z", new Tracked());
        CHECK( Tracked::Live == 3 );

        b = a;                         // must release y, z
        CHECK( Tracked::Live == 2 );

        CHECK( a.erase("x") == 1 );    // must delete
        CHECK( Tracked::Live == 1 );
        CHECK( a.erase("x") == 0 );

        JsonArray  ary, ary2;
        ary.insert(new Tracked());
        ary.insert(new Tracked());
        ary2.insert(new Tracked());
        CHECK( Tracked::Live == 4 );

        ary.erase(ary.begin());        // must delete
        CHECK( Tracked::Live == 3 );

        ary = ary2;                    // must release old, clone new
        CHECK( Tracked::Live == 3 );
    }
    CHECK( Tracked::Live == 0 );
}


static void
testEscaping()
{
    JsonObject  obj;
    std::string val = "q\"b\\s/n\nt\tc\x01 utf8:\xc3\xa9";

    obj.insert("k\"ey", new JsonString(val));

    std::string out = obj.toString();
    CHECK( out == "{ \"k\\\"ey\" : \"q\\\"b\\\\s/n\\nt\\tc\\u0001 utf8:\xc3\xa9\" }" );

    JSON j;
    CHECK( j.parse(out) );
    CHECK( j.json().exists("k\"ey") );
    CHECK( static_cast<JsonString*>(j.json()["k\"ey"])->value() == val );
    CHECK( j.json().toString() == out );

    // bare value remains unescaped
    CHECK( JsonString("a\"b").toString() == "a\"b" );
    CHECK( JSON::ToString(j.json()["k\"ey"], false) == val );
}


static void
testUnicodeEscapes()
{
    JSON j;

    CHECK( j.parse("{\"a\":\"\\u0041\\u00e9\\u20AC\\ud83d\\ude00\"}") );
    CHECK( static_cast<JsonString*>(j.json()["a"])->value()
           == "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80" );

    CHECK( ! parses("{\"a\":\"\\ud83d\"}") );       // lone high surrogate
    CHECK( ! parses("{\"a\":\"\\ude00\"}") );       // lone low surrogate
    CHECK( ! parses("{\"a\":\"\\u12\"}") );         // short escape
    CHECK( ! parses("{\"a\":\"\\q\"}") );           // invalid escape
}


static void
testControlChars()
{
    JSON j;

    // raw control characters (U+0000 - U+001F) are rejected in values
    CHECK( ! parses("{\"a\":\"x\ty\"}") );
    CHECK( ! parses("{\"a\":\"x\ny\"}") );
    CHECK( ! parses("{\"a\":\"x\ry\"}") );
    CHECK( ! parses("{\"a\":\"x\x01y\"}") );
    CHECK( ! parses("{\"a\":\"x\x1fy\"}") );
    CHECK( ! parses(std::string("{\"a\":\"x\0y\"}", 11)) );

    // ... and in keys
    CHECK( ! parses("{\"k\tey\":1}") );

    // escaped forms are accepted and decoded
    CHECK( j.parse("{\"a\":\"x\\ty\\n\\u0001\\u0000z\"}") );
    CHECK( static_cast<JsonString*>(j.json()["a"])->value()
           == std::string("x\ty\n\x01\0z", 7) );

    // DEL (0x7f), UTF-8 bytes and whitespace outside strings are fine
    CHECK( parses("{\"a\":\"x\x7fy\"}") );
    CHECK( parses("{\"a\":\"\xc3\xa9\xe2\x82\xac\"}") );
    CHECK( parses("{\n\t\"a\" :\r\n \"b\"\n}") );

    // serialized control characters round-trip through escaping
    JsonObject  obj;
    obj.insert("c", new JsonString(std::string("\x01\x1f\t\0", 4)));
    CHECK( j.parse(obj.toString()) );
    CHECK( static_cast<JsonString*>(j.json()["c"])->value()
           == std::string("\x01\x1f\t\0", 4) );
}


static void
testNumbers()
{
    CHECK( JsonNumber(1234567.0).toString() == "1234567" );
    CHECK( JsonNumber(0.1).toString() == "0.1" );
    CHECK( JsonNumber(120).toString() == "120" );
    CHECK( JsonNumber(-1.5e-7).toString() == "-1.5e-07" );
    CHECK( JsonNumber(1.0 / 0.0).toString() == "null" );

    JSON j;
    CHECK( j.parse("{\"pi\":3.141592653589793,\"big\":12995200000,\"neg\":-0.5E+2}") );
    CHECK( static_cast<JsonNumber*>(j.json()["pi"])->value() == 3.141592653589793 );
    CHECK( static_cast<JsonNumber*>(j.json()["neg"])->value() == -50.0 );
    CHECK( j.json().toString()
           == "{ \"big\" : 12995200000, \"neg\" : -0.5E+2, \"pi\" : 3.141592653589793 }" );

    CHECK( ! parses("{\"a\":1-2e}") );
    CHECK( ! parses("{\"a\":01}") );
    CHECK( ! parses("{\"a\":1.}") );
    CHECK( ! parses("{\"a\":.5}") );
    CHECK( ! parses("{\"a\":-}") );
    CHECK( ! parses("{\"a\":1e}") );
    CHECK( ! parses("{\"a\":+1}") );
}


static void
testStrictness()
{
    CHECK( parses("{}") );
    CHECK( parses(" { } ") );
    CHECK( parses("{\"a\":[]}") );
    CHECK( parses("{\"a\" : [ true , false , null , { } , [ ] ] }") );
    CHECK( parses("{\r\n\t\"a\":\r\n\t{\"b\":[true,null,{\"c\":-1.5e2}]}\r\n}") );

    CHECK( ! parses("{\"a\":1,}") );
    CHECK( ! parses("{\"a\":[1,]}") );
    CHECK( ! parses("{,}") );
    CHECK( ! parses("{\"a\":[,1]}") );
    CHECK( ! parses("{\"a\":1 \"b\":2}") );
    CHECK( ! parses("{\"a\":tr ue}") );
    CHECK( ! parses("{\"a\":nul}") );
    CHECK( ! parses("{\"a\":@}") );
    CHECK( ! parses("{a:1}") );

    // duplicate keys are a parse error rather than an exception
    bool  ok = true;
    try {
        ok = parses("{\"a\":1,\"a\":2}");
    } catch ( ... ) {
        ok = true;
    }
    CHECK( ! ok );
}


static std::string
nested ( size_t depth, const std::string & inner = "1" )
{
    // root object + (depth - 1) nested arrays
    std::string  str = "{\"a\":";

    for ( size_t i = 1; i < depth; ++i )
        str.push_back('[');
    str.append(inner);
    for ( size_t i = 1; i < depth; ++i )
        str.push_back(']');
    str.push_back('}');

    return str;
}


static void
testDepthLimit()
{
    JSON j;

    CHECK( j.getMaxDepth() == 200 );
    CHECK( j.parse(nested(200)) );
    CHECK( ! j.parse(nested(201)) );
    CHECK( ! j.parse(nested(201, "{}")) );   // object at depth 201
    CHECK( j.parse(nested(199, "{}")) );     // object at depth 200

    // hostile input fails fast instead of overflowing the stack
    CHECK( ! j.parse(nested(1000000)) );

    // depth is restored after failures, so the limit stays exact
    CHECK( j.parse(nested(200)) );

    j.setMaxDepth(3);
    CHECK( j.getMaxDepth() == 3 );
    CHECK( j.parse("{\"a\":{\"b\":[1]}}") );
    CHECK( ! j.parse("{\"a\":{\"b\":[[1]]}}") );
    CHECK( ! j.parse("{\"a\":[{\"b\":{}}]}") );

    j.setMaxDepth(1);
    CHECK( j.parse("{\"a\":1}") );
    CHECK( ! j.parse("{\"a\":[]}") );

    j.setMaxDepth(5000);
    CHECK( j.parse(nested(5000)) );
    CHECK( ! j.parse(nested(5001)) );

    JSON  cpy(j);
    CHECK( cpy.getMaxDepth() == 5000 );

    // constructor limits apply to the initial parse
    JSON  k("", 2);
    CHECK( k.getMaxDepth() == 2 );

    bool  thrown = false;
    try {
        JSON  m(nested(3), 2);
    } catch ( std::runtime_error & ) {
        thrown = true;
    }
    CHECK( thrown );

    std::istringstream  strm(nested(3));
    JSON  n(strm, 3);
    CHECK( n.json().size() == 1 );
}


static void
testDocumentRoot()
{
    JSON j;

    CHECK( j.getRootType() == JSON_OBJECT );
    CHECK( j.empty() );

    // RFC 4627: a document may be an object or an array
    CHECK( j.parse(" [1, \"two\", {\"three\":3}, [4]] ") );
    CHECK( j.getRootType() == JSON_ARRAY );
    CHECK( j.getArray().size() == 4 );
    CHECK( j.json().empty() );
    CHECK( ! j.empty() );
    CHECK( j.getArray().toString() == "[ 1, \"two\", { \"three\" : 3 }, [ 4 ] ]" );

    CHECK( j.parse("[]") );
    CHECK( j.getRootType() == JSON_ARRAY );
    CHECK( j.empty() );

    // parsing an object resets the root type and drops the array
    CHECK( j.parse("[1]") );
    CHECK( j.parse("{\"a\":1}") );
    CHECK( j.getRootType() == JSON_OBJECT );
    CHECK( j.getArray().empty() );
    CHECK( j.json().size() == 1 );

    // merging requires the same (or an empty) root
    CHECK( ! j.parse("[2]", false) );
    CHECK( j.parse("{\"b\":2}", false) );
    CHECK( j.json().size() == 2 );

    CHECK( j.parse("[1]") );
    CHECK( j.parse("[2, 3]", false) );
    CHECK( j.getArray().size() == 3 );
    CHECK( ! j.parse("{\"a\":1}", false) );

    j.clear();
    CHECK( j.getRootType() == JSON_OBJECT );
    CHECK( j.parse("[1]", false) );               // empty root may change type
    CHECK( j.getRootType() == JSON_ARRAY );

    // scalars are not valid RFC 4627 documents
    CHECK( ! parses("1") );
    CHECK( ! parses("\"str\"") );
    CHECK( ! parses("true") );
    CHECK( ! parses("null") );
    CHECK( ! parses("") );
    CHECK( ! parses("   ") );

    // array root constructor, copies and depth accounting
    JsonArray  ary;
    ary.insert(new JsonInteger(7));
    JSON  ja(ary);
    CHECK( ja.getRootType() == JSON_ARRAY );
    JSON  jb(ja);
    CHECK( jb.getRootType() == JSON_ARRAY );
    CHECK( jb.getArray().toString() == "[ 7 ]" );

    std::istringstream  strm("[1, 2]");
    JSON  jc(strm);
    CHECK( jc.getRootType() == JSON_ARRAY );

    j.setMaxDepth(1);
    CHECK( j.parse("[1]") );
    CHECK( ! j.parse("[[1]]") );
}


static void
testSurroundingText()
{
    JSON j;

    // strings must contain only the document and whitespace
    CHECK( parses(" \r\n\t{\"a\":1} \n") );
    CHECK( ! parses("{\"a\":1} xyz") );
    CHECK( ! parses("{\"a\":1}}") );
    CHECK( ! parses("{\"a\":1}{\"b\":2}") );
    CHECK( ! parses("xx{\"a\":1}") );
    CHECK( ! parses("// c\n{\"a\":1}") );

    CHECK( ! j.parse("{\"a\":1} xyz") );
    CHECK( j.getErrorPos() == 8 );

    // a leading UTF-8 byte order mark is accepted
    CHECK( parses("\xEF\xBB\xBF{\"a\":1}") );
    CHECK( parses("\xEF\xBB\xBF [1]") );
    CHECK( ! parses("\xEF\xBB{\"a\":1}") );

    // streams read one document at a time, leaving the remainder
    std::istringstream  strm("{\"a\":1}\n[2]  {\"c\":3}");

    CHECK( j.parse(strm) );
    CHECK( j.getRootType() == JSON_OBJECT && j.json().exists("a") );
    CHECK( j.parse(strm) );
    CHECK( j.getRootType() == JSON_ARRAY && j.getArray().size() == 1 );
    CHECK( j.parse(strm) );
    CHECK( j.json().exists("c") );
    CHECK( ! j.parse(strm) );                     // end of stream

    std::istringstream  junk("junk {\"a\":1}");
    CHECK( ! j.parse(junk) );
}


/** numpunct facet using a comma decimal point and digit grouping */
class CommaPunct : public std::numpunct<char> {
  protected:
    virtual char        do_decimal_point() const { return ','; }
    virtual char        do_thousands_sep() const { return '.'; }
    virtual std::string do_grouping()      const { return "\3"; }
};


static void
testNumberRange()
{
    JSON j;

    // out of double range is still a valid, exactly preserved number
    CHECK( parses("{\"a\":1e400}") );
    CHECK( parses("[1e309]") );
    CHECK( j.parse("[-1e400]") );
    {
        JsonNumber * n = static_cast<JsonNumber*>(j.getArray()[0]);
        double       d = 0.0;
        CHECK( n->toString() == "-1e400" );
        CHECK( ! n->asDouble(d) );
    }
    CHECK( j.parse("{\"a\":1e-400}") );         // underflow is not an error
    CHECK( static_cast<JsonNumber*>(j.json()["a"])->value() == 0.0 );
    CHECK( j.parse("{\"a\":1.7976931348623157e308}") );

    // parsing and output are independent of the global locale
    std::locale  prev = std::locale::global(std::locale(std::locale::classic(),
                                                        new CommaPunct()));

    CHECK( j.parse("{\"a\":1.5,\"b\":1234567}") );
    CHECK( static_cast<JsonNumber*>(j.json()["a"])->value() == 1.5 );
    CHECK( j.json().toString() == "{ \"a\" : 1.5, \"b\" : 1234567 }" );
    CHECK( JsonInteger(1234567).toString() == "1234567" );
    CHECK( JsonLong(-9876543210L).toString() == "-9876543210" );

    std::locale::global(prev);
}


static void
testNumberPrecision()
{
    JSON j;

    CHECK( j.parse("{\"a\":9223372036854775807,\"b\":-9223372036854775808,"
                   "\"c\":18446744073709551615,\"d\":9223372036854775808,"
                   "\"e\":12345678901234567890.123456789012345678}") );

    // output round-trips exactly
    CHECK( j.json().toString() ==
           "{ \"a\" : 9223372036854775807, \"b\" : -9223372036854775808, "
           "\"c\" : 18446744073709551615, \"d\" : 9223372036854775808, "
           "\"e\" : 12345678901234567890.123456789012345678 }" );

    int64_t   i = 0;
    uint64_t  u = 0;
    JsonNumber * a = static_cast<JsonNumber*>(j.json()["a"]);
    JsonNumber * b = static_cast<JsonNumber*>(j.json()["b"]);
    JsonNumber * c = static_cast<JsonNumber*>(j.json()["c"]);
    JsonNumber * d = static_cast<JsonNumber*>(j.json()["d"]);
    JsonNumber * e = static_cast<JsonNumber*>(j.json()["e"]);

    CHECK( a->asInt64(i) && i == INT64_MAX );
    CHECK( b->asInt64(i) && i == INT64_MIN );
    CHECK( ! c->asInt64(i) );
    CHECK( c->asUInt64(u) && u == UINT64_MAX );
    CHECK( ! d->asInt64(i) );
    CHECK( d->asUInt64(u) && u == 9223372036854775808ULL );
    CHECK( ! b->asUInt64(u) );
    CHECK( ! e->asInt64(i) );

    // integral forms convert exactly, fractions do not
    CHECK( JsonNumber(std::string("1e3")).asInt64(i) && i == 1000 );
    CHECK( JsonNumber(std::string("2.50e1")).asInt64(i) && i == 25 );
    CHECK( JsonNumber(std::string("-0")).asUInt64(u) && u == 0 );
    CHECK( ! JsonNumber(std::string("1.5")).asInt64(i) );
    CHECK( ! JsonNumber(std::string("1e30")).asInt64(i) );
    CHECK( JsonNumber(5000000000LL).asInt64(i) && i == 5000000000LL );

    // decimal digits and scale
    JsonDecimal  dec;
    CHECK( e->decimal(dec) );
    CHECK( ! dec.negative && dec.digits == "12345678901234567890123456789012345678" );
    CHECK( dec.scale == 18 && dec.precision() == 38 );

    CHECK( JsonNumber(std::string("-0.0050")).decimal(dec) );
    CHECK( dec.negative && dec.digits == "50" && dec.scale == 4 );
    CHECK( JsonNumber(std::string("1.5e3")).decimal(dec) );
    CHECK( dec.digits == "1500" && dec.scale == 0 );
    CHECK( JsonNumber(std::string("1.5e-3")).decimal(dec) );
    CHECK( dec.digits == "15" && dec.scale == 4 );
    CHECK( ! JsonNumber(std::string("1e999999")).decimal(dec) );

    // numeric equality and validation
    CHECK( JsonNumber(std::string("1.50")) == JsonNumber(std::string("15e-1")) );
    CHECK( JsonNumber(std::string("0.0")) == JsonNumber(std::string("-0")) );
    CHECK( JsonNumber(std::string("1")) != JsonNumber(std::string("-1")) );
    CHECK( JsonNumber(1.5).toString() == "1.5" );

    JsonNumber n;
    CHECK( ! n.setText("01") );
    CHECK( ! n.setText("1.") );
    CHECK( ! n.setText("") );
    CHECK( n.setText("-1.5E+10") && n.toString() == "-1.5E+10" );

    JsonType * cl = e->clone();
    CHECK( cl->toString() == e->toString() );
    delete cl;
}


static void
testInsertOwnership()
{
    Tracked::Live = 0;
    {
        JsonObject  obj;
        Tracked   * t = new Tracked();
        bool        thrown = false;

        obj.insert("x", t);
        CHECK( Tracked::Live == 1 );

        // duplicate key: the new item is deleted, not leaked
        try {
            obj.insert("x", new Tracked());
        } catch ( std::runtime_error & ) {
            thrown = true;
        }
        CHECK( thrown );
        CHECK( Tracked::Live == 1 );

        // re-inserting the stored value must not delete it
        thrown = false;
        try {
            obj.insert("x", t);
        } catch ( std::runtime_error & ) {
            thrown = true;
        }
        CHECK( thrown );
        CHECK( Tracked::Live == 1 );
        CHECK( obj["x"] == t );
    }
    CHECK( Tracked::Live == 0 );
}


static void
testStreamState()
{
    JSON j;

    // on error the stream is left at the error position
    std::istringstream  bad("{\"a\":@} rest");
    CHECK( ! j.parse(bad) );
    CHECK( j.getErrorPos() == 5 );
    CHECK( bad.good() );
    CHECK( bad.tellg() == std::streampos(5) );

    // and with its state flags intact
    std::istringstream  trunc("{\"a\":1");
    CHECK( ! j.parse(trunc) );
    CHECK( trunc.eof() );

    // on success the stream is positioned after the document
    std::istringstream  good("{\"a\":1}xyz");
    CHECK( j.parse(good) );
    std::string  rest;
    good >> rest;
    CHECK( rest == "xyz" );
}


static void
testTypeNames()
{
    CHECK( JSON::TypeToString(JSON_OBJECT)  == "JSON Object" );
    CHECK( JSON::TypeToString(JSON_ARRAY)   == "JSON Array" );
    CHECK( JSON::TypeToString(JSON_NUMBER)  == "JSON Number" );
    CHECK( JSON::TypeToString(JSON_STRING)  == "JSON String" );
    CHECK( JSON::TypeToString(JSON_BOOLEAN) == "JSON Boolean" );
    CHECK( JSON::TypeToString(JSON_NULL)    == "JSON Null" );
}


static void
testErrorState()
{
    JSON j;

    CHECK( ! j.parse("  {\"a\":@}") );
    CHECK( j.getErrorPos() == 7 );
    CHECK( ! j.getErrorStr().empty() );

    CHECK( j.parse("{\"a\":1}") );
    CHECK( j.getErrorPos() == 0 );
    CHECK( j.getErrorStr().empty() );
}

// ------------------------------------------------------------------------- //

int main()
{
    testTruncatedInput();
    testStreamConstructor();
    testDeepCopy();
    testOwnership();
    testEscaping();
    testUnicodeEscapes();
    testControlChars();
    testNumbers();
    testStrictness();
    testDepthLimit();
    testDocumentRoot();
    testSurroundingText();
    testNumberRange();
    testNumberPrecision();
    testInsertOwnership();
    testStreamState();
    testTypeNames();
    testErrorState();

    std::cout << "jsonregress: " << (Checks - Failures) << "/" << Checks
              << " checks passed" << std::endl;

    return ( Failures == 0 ) ? 0 : 1;
}
