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
           == "{ \"big\" : 12995200000, \"neg\" : -50, \"pi\" : 3.141592653589793 }" );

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
testErrorState()
{
    JSON j;

    CHECK( ! j.parse("xx{\"a\":@}") );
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
    testNumbers();
    testStrictness();
    testDepthLimit();
    testErrorState();

    std::cout << "jsonregress: " << (Checks - Failures) << "/" << Checks
              << " checks passed" << std::endl;

    return ( Failures == 0 ) ? 0 : 1;
}
