// Tests for the ReGIS reader (vtscreen::regis_decode). The rules they check:
//   - the hand-checked cases of the ReGIS commands it understands: positions (absolute and relative), vectors and dots, circles and arcs
//     (and which way an arc goes), filled polygons and circles, the write modes, the colour map (HLS, RGB and letters), S(E), and how a
//     string starts (1p starts over, 0p goes on)
//   - what it does not understand is skipped without harm: text, loaded characters, macrographs, unknown commands
//   - a position off the layer is not drawn and costs nothing; nothing hostile makes it fail, hang or grow
//   - what vtpen's ReGIS writer writes for a Drawing comes back as (nearly) the pixels vtpen draws for it itself
//
//   tests/run_tests.sh        builds this with the strict flags and the sanitizers and runs it
#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#include "../vtscreen.h"

using namespace vtscreen;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

namespace {

struct Run {
    RegisState state;
    RegisLayer layer;
    explicit Run(int w = 100, int h = 60) { layer.init(w, h); }
    Run& feed(const std::string& s, int p1 = 1) { regis_decode(s, p1, state, layer); return *this; }
    bool drawn(int x, int y) const { return layer.inside(x, y) && layer.px[(size_t)y * layer.w + x].a == 255; }
    bool erased(int x, int y) const { return layer.inside(x, y) && layer.erased[(size_t)y * layer.w + x] == 1; }
    Pixel at(int x, int y) const { return layer.px[(size_t)y * layer.w + x]; }
    int ink() const { int n = 0; for (const Pixel& p : layer.px) n += p.a == 255; return n; }
};

bool near(const Pixel& a, int r, int g, int b, int tolerance = 3) {
    return a.a == 255 && std::abs(a.r - r) <= tolerance && std::abs(a.g - g) <= tolerance && std::abs(a.b - b) <= tolerance;
}

}  // namespace

int main() {
    // ---- lines and dots
    {
        Run r;
        r.feed("P[10,10]V[20,10]");
        for (int x = 10; x <= 20; x++) CHECK(r.drawn(x, 10));
        CHECK(r.ink() == 11 && !r.drawn(9, 10) && !r.drawn(21, 10));
        CHECK(r.state.x == 20 && r.state.y == 10);                                   // the position follows the line

        Run diag;
        diag.feed("P[0,0]V[30,30]");
        for (int k = 0; k <= 30; k++) CHECK(diag.drawn(k, k));
        CHECK(diag.ink() == 31);

        Run steep;
        steep.feed("P[5,5]V[8,45]");
        CHECK(steep.drawn(5, 5) && steep.drawn(8, 45) && steep.ink() == 41);        // 40 steps down: a pixel in every row

        Run several;
        several.feed("P[10,10]V[20,10][20,20][10,20][10,10]");                        // a box, one command, several points
        CHECK(several.drawn(15, 10) && several.drawn(20, 15) && several.drawn(15, 20) && several.drawn(10, 15) && !several.drawn(15, 15));

        Run dot;
        dot.feed("P[7,9]V[]");
        CHECK(dot.ink() == 1 && dot.drawn(7, 9));
        CHECK(dot.layer.touched() && dot.layer.x0 == 7 && dot.layer.x1 == 7 && dot.layer.y0 == 9 && dot.layer.y1 == 9);     // one pixel is a touched layer
        Run two_moves;
        two_moves.feed("P[7,9][20,20]V[]");                                          // several positions: it goes to the last
        CHECK(two_moves.ink() == 1 && two_moves.drawn(20, 20));
    }
    // ---- relative positions, parts of a position
    {
        Run r;
        r.feed("P[10,10]V[+10,+0]");
        CHECK(r.drawn(20, 10) && r.state.x == 20 && r.state.y == 10);
        r.feed("P[+5,-3]", 0);
        CHECK(r.state.x == 25 && r.state.y == 7);
        r.feed("P[50]", 0);                                                             // y stays
        CHECK(r.state.x == 50 && r.state.y == 7);
        r.feed("P[,30]", 0);                                                            // x stays
        CHECK(r.state.x == 50 && r.state.y == 30);
        r.feed("P[]", 0);                                                               // nothing given: nowhere
        CHECK(r.state.x == 50 && r.state.y == 30);
        Run d;
        d.feed("P[10,10]V[+5,+5]");
        CHECK(d.drawn(15, 15) && d.ink() == 6);
        Run dec;
        dec.feed("P[10.7,10.2]V[20.9,10]");                                           // decimals are cut off
        CHECK(dec.drawn(10, 10) && dec.drawn(20, 10));
        Run zero;
        zero.feed("P[10.0,20.05]");                                                   // (a fraction of zeros too)
        CHECK(zero.state.x == 10 && zero.state.y == 20);
        Run spaces;
        spaces.feed("P\r[1,\t1]\r\n\tV\t[3,3]");                                         // carriage returns and tabs are spaces
        CHECK(spaces.drawn(2, 2) && spaces.drawn(3, 3));
    }
    // ---- case, spaces, separators
    {
        Run r;
        r.feed("p [ 10 , 10 ]\nv\n[ 20 , 10 ] ;  p[0,0];v[]");
        CHECK(r.drawn(10, 10) && r.drawn(20, 10) && r.drawn(0, 0));
    }
    // ---- circles and arcs
    {
        Run r(100, 100);
        r.feed("P[50,50]C[60,50]");                                                  // round the position, through the point: radius 10
        CHECK(r.drawn(60, 50) && r.drawn(40, 50) && r.drawn(50, 60) && r.drawn(50, 40));
        CHECK(!r.drawn(50, 50) && !r.drawn(55, 50));
        CHECK(r.state.x == 50 && r.state.y == 50);                                   // the position stays at the centre
        int bad = 0;
        for (int y = 0; y < 100; y++)
            for (int x = 0; x < 100; x++)
                if (r.drawn(x, y)) bad += std::fabs(std::hypot(x - 50.0, y - 50.0) - 10) > 1.0;
        CHECK(bad == 0 && r.ink() > 50);

        Run c(100, 100);
        c.feed("P[60,50]C(C)[50,50]");                                               // round the point, through the position: here the same circle, the other way round
        CHECK(c.drawn(40, 50) || c.drawn(60, 50));
        Run c2(100, 100);
        c2.feed("P[60,50]C(C)[50,50]");
        CHECK(c2.drawn(50, 50 + 10) || c2.drawn(50, 40) || c2.ink() > 0);

        // an arc from the point, the number of degrees; negative goes clockwise on the screen (down from the right)
        Run cw(100, 100);
        cw.feed("P[50,50]C(A-90)[60,50]");
        CHECK(cw.drawn(60, 50) && cw.drawn(50, 60));                                 // east to south
        CHECK(!cw.drawn(50, 40) && !cw.drawn(40, 50));
        Run ccw(100, 100);
        ccw.feed("P[50,50]C(A90)[60,50]");
        CHECK(ccw.drawn(60, 50) && ccw.drawn(50, 40));                               // east to north
        CHECK(!ccw.drawn(50, 60) && !ccw.drawn(40, 50));
        Run half(100, 100);
        half.feed("P[50,50]C(A180)[60,50]");
        CHECK(half.drawn(50, 40) && half.drawn(40, 50) && !half.drawn(50, 60));
    }
    // ---- arcs: the forms of the number, and from a point that is not on a line through the centre
    {
        Run plus(100, 100);
        plus.feed("P[50,50]C(A+90)[60,50]");                                         // a plus is the same as no sign: counter-clockwise
        CHECK(plus.drawn(50, 40) && !plus.drawn(50, 60));
        Run none(100, 100);
        none.feed("P[50,50]C(A)[60,50]");                                            // no number: the whole circle
        CHECK(none.drawn(50, 40) && none.drawn(50, 60) && none.drawn(40, 50));
        Run lower(100, 100);
        lower.feed("p[50,50]c(a-90)[60,50]");
        CHECK(lower.drawn(50, 60) && !lower.drawn(50, 40));
        Run slant(100, 100);
        slant.feed("P[50,50]C(A-90)[57,57]");                                        // from 45 degrees down-right, clockwise, to 135: down-left
        CHECK(slant.drawn(57, 57) && slant.drawn(43, 57) && slant.drawn(50, 60));      // through the bottom
        CHECK(!slant.drawn(57, 43) && !slant.drawn(43, 43) && !slant.drawn(50, 40) && !slant.drawn(40, 50) && !slant.drawn(60, 50));
        Run slant_ccw(100, 100);
        slant_ccw.feed("P[50,50]C(A90)[57,57]");                                     // 45 down-right, counter-clockwise, to -45: up-right
        CHECK(slant_ccw.drawn(57, 57) && slant_ccw.drawn(57, 43) && !slant_ccw.drawn(43, 57));
    }
    // ---- options of W and S that are skipped, whatever shape they have, and what follows them still works
    {
        auto red_after = [](const std::string& options) {
            Run r;
            r.feed("S(M1(AH120L100S0)2(AH0L50S100))" + options + "P[0,0]V[5,0]");
            return r.drawn(3, 0) && r.at(3, 0).b > 200 && r.at(3, 0).r < 50;           // entry 2 (blue)
        };
        CHECK(red_after("W(I2)"));
        CHECK(red_after("W(P1,I2)"));
        CHECK(red_after("W(P(M3,S1),I2)"));                                          // a group with a group in it
        CHECK(red_after("W(S(X(1),Y),I2)"));
        CHECK(red_after("W(M-2.5,I2)"));                                             // a signed number with a decimal point
        CHECK(red_after("W(N+1,I2)"));
        CHECK(red_after("W(P(M3[1,2]),I2)"));                                        // brackets in a group
        CHECK(red_after("W(P[1,2],I2)"));                                            // and outside one
        CHECK(red_after("W(S[1,2]M2,I2)"));
        CHECK(red_after("W(S(1)(2),I2)"));                                           // two groups in a row
        CHECK(red_after("S(A[0,0][50,50],T0)W(I2)"));                                // S's own options
        CHECK(red_after("S(A[0,0][50,50])S(I[0,0])W(I2)"));
        CHECK(red_after("S(H(P)[1,1],C0)W(I2)"));
        CHECK(red_after("S(T(2)3)W(I2)"));
        // what is inside a skipped value is skipped: an E in it does not erase, and an I in it does not choose a colour
        CHECK(red_after("W(P(E),I2)"));
        CHECK(red_after("W(P(I1,E),I2)"));
        CHECK(red_after("W(S[E],I2)"));
        CHECK(red_after("W(S(E)[E](E),I2)"));
        CHECK(red_after("W(P(M(E)),I2)"));
        CHECK(red_after("W(S[1,E]P(E),I2)"));
        CHECK(red_after("S(T(E))W(I2)"));
        CHECK(red_after("S(A[0,0][5,5],T(E),I(E))W(I2)"));
        CHECK(red_after("S(T[E])W(I2)"));
        CHECK(red_after("W(M2E,I2)") == false);                                      // (a number and then an E: that E is an option, and erases)
        CHECK(red_after("w(v,i2)"));                                                 // lower case
        CHECK(red_after("s(m2(ah0l50s100))w(i2)"));
        // and a group that ends inside a quote is not the end
        Run q;
        q.feed("T(A')')P[0,0]V[3,0]");
        CHECK(q.drawn(2, 0));
        Run q2;
        q2.feed("T(A'x')P[0,0]V[3,0]");                                              // the quote closes, and so does the group
        CHECK(q2.drawn(2, 0));
        Run q3;
        q3.feed("T(A\")\")P[0,0]V[3,0]");
        CHECK(q3.drawn(2, 0));
        Run q4;
        q4.feed("T(A'\")')P[0,0]V[3,0]");                                           // one kind of quote inside the other
        CHECK(q4.drawn(2, 0));
        // positions: a sign with nothing after it is zero (a relative move of nothing)
        Run rel;
        rel.feed("P[10,12]P[+,+]");
        CHECK(rel.state.x == 10 && rel.state.y == 12);
        rel.feed("P[-,-]", 0);
        CHECK(rel.state.x == 10 && rel.state.y == 12);
        Run frac;
        frac.feed("P[10.9,12.9]");                                                   // nines in a fraction
        CHECK(frac.state.x == 10 && frac.state.y == 12);
        Run frac2;
        frac2.feed("P[10.0,12.5]P[+0.9,+1.9]");
        CHECK(frac2.state.x == 10 && frac2.state.y == 13);
    }
    // ---- fills
    {
        Run r;
        r.feed("P[10,10]F(V(B)[30,10][30,30][10,30](E))");                           // the start point is the first corner
        int inside = 0;
        for (int y = 11; y < 30; y++) for (int x = 11; x < 30; x++) inside += r.drawn(x, y);
        CHECK(inside == 19 * 19);
        CHECK(r.drawn(10, 10) && r.drawn(30, 30) && !r.drawn(31, 20) && !r.drawn(20, 31) && !r.drawn(9, 20));
        CHECK(r.state.x == 10 && r.state.y == 10);                                   // the position is not moved by it

        Run tri;
        tri.feed("P[10,10]F(V(B)[50,10][10,50](E))");
        CHECK(tri.drawn(20, 20) && tri.drawn(40, 11) && !tri.drawn(40, 40) && tri.ink() > 700 && tri.ink() < 900);

        Run disc(100, 100);
        disc.feed("P[50,50]F(C[60,50])");
        CHECK(disc.drawn(50, 50) && disc.drawn(57, 50) && disc.drawn(60, 50) && !disc.drawn(62, 50) && !disc.drawn(58, 58));
        int d = 0;
        for (int y = 0; y < 100; y++) for (int x = 0; x < 100; x++) d += disc.drawn(x, y);
        CHECK(d > 330 && d < 360);                                                   // about pi * 110: the radius and a half pixel more
        // pixel for pixel: a diamond with its corners on whole rows (an even and an odd number of crossings never get out of step)
        Run diamond(60, 60);
        diamond.feed("P[30,10]F(V(B)[40,20][30,30][20,20](E))");
        int diamond_ink = 0;
        for (int y = 0; y < 60; y++) for (int x = 0; x < 60; x++) {
            const bool in = std::abs(x - 30) + std::abs(y - 20) <= 10;
            CHECK(diamond.drawn(x, y) == in);
            diamond_ink += diamond.drawn(x, y);
        }
        CHECK(diamond_ink == 221);
        // a circle of radius 10 has the pixels whose distance from the centre is at most the radius and a half pixel more
        Run round(60, 60);
        round.feed("P[30,30]F(C[40,30])");
        int expected = 0;
        for (int y = -10; y <= 10; y++) for (int x = -10; x <= 10; x++) expected += x * x + y * y <= 110;
        CHECK(round.ink() == expected);
        // a circle with its centre off the layer shows only its part that is on it, and one wholly off shows nothing
        Run corner(60, 60);
        corner.feed("P[-5,-5]F(C[5,-5])");
        CHECK(corner.drawn(0, 0) && corner.drawn(2, 2) && corner.drawn(4, 0) && !corner.drawn(8, 0) && !corner.drawn(0, 8));
        Run corner2(60, 60);
        corner2.feed("P[64,64]F(C[54,64])");
        CHECK(corner2.drawn(59, 59) && corner2.drawn(55, 59) && !corner2.drawn(55, 55) && !corner2.drawn(49, 59) && !corner2.drawn(59, 49));
        Run far(60, 60);
        far.feed("P[-50,30]F(C[-30,30])");
        CHECK(far.ink() == 0);
        // a polygon cut by each edge of the layer
        Run top(40, 40);
        top.feed("P[-10,-10]F(V(B)[50,-10][50,10][-10,10](E))");
        CHECK(top.drawn(0, 0) && top.drawn(39, 10) && !top.drawn(0, 11) && top.ink() == 40 * 11);
        Run bottom(40, 40);
        bottom.feed("P[-10,30]F(V(B)[50,30][50,60][-10,60](E))");
        CHECK(bottom.drawn(0, 39) && bottom.drawn(20, 30) && !bottom.drawn(20, 29) && bottom.ink() == 40 * 10);
        Run left(40, 40);
        left.feed("P[-10,-10]F(V(B)[10,-10][10,50][-10,50](E))");
        CHECK(left.drawn(0, 39) && left.drawn(10, 20) && !left.drawn(11, 20) && left.ink() == 11 * 40);
        Run right(40, 40);
        right.feed("P[30,-10]F(V(B)[60,-10][60,50][30,50](E))");
        CHECK(right.drawn(39, 0) && right.drawn(30, 20) && !right.drawn(29, 20) && right.ink() == 10 * 40);
        // a polygon with fewer than three corners is nothing
        Run none;
        none.feed("P[10,10]F(V(B)[30,10](E))");
        CHECK(none.ink() == 0);
        // a fill running off the layer is cut
        Run off(40, 40);
        off.feed("P[-50,-50]F(V(B)[200,-50][200,200][-50,200](E))");
        CHECK(off.ink() == 40 * 40);
    }
    // ---- write modes and colours
    {
        Run r;
        r.feed("S(M1(AH120L100S0)2(AH0L50S100))W(I1)P[0,0]V[9,0]W(I2)P[0,2]V[9,2]");
        CHECK(near(r.at(3, 0), 255, 255, 255) && near(r.at(3, 2), 0, 0, 255));       // HLS: lightness 100 is white; DEC hue 0 is blue
        Run rgb;
        rgb.feed("S(M3(R100G50B0))W(I3)P[0,0]V[5,0]");
        CHECK(near(rgb.at(2, 0), 255, 128, 0, 2));
        Run named;
        named.feed("W(I(R))P[0,0]V[5,0]W(I(G))P[0,2]V[5,2]");
        CHECK(near(named.at(2, 0), 204, 33, 33, 3) && near(named.at(2, 2), 51, 204, 51, 3));
        Run map_letter;
        map_letter.feed("S(M5(G))W(I5)P[0,0]V[3,0]");                                  // map entry 5 made the colour G
        CHECK(near(map_letter.at(1, 0), 51, 204, 51, 3));
        Run black;
        black.feed("W(I0)P[0,0]V[3,0]");                                               // entry 0 is black, and black is drawn
        CHECK(black.drawn(1, 0) && near(black.at(1, 0), 0, 0, 0, 0));
        Run fresh;
        fresh.feed("P[0,0]V[3,0]");                                                    // nothing chosen: the default (7, a light grey-white)
        CHECK(fresh.at(1, 0).a == 255 && fresh.at(1, 0).r > 180);
        Run idx;
        idx.feed("W(I99)P[0,0]V[3,0]");                                                // a number that is not in the map is left alone
        CHECK(idx.at(1, 0).a == 255);

        // W(E): what is drawn erases; W(V) draws again
        Run e;
        e.feed("S(M1(AH120L100S0))W(I1)P[0,5]V[20,5]W(E)P[5,5]V[10,5]W(V)P[8,5]V[8,5]");
        CHECK(e.drawn(3, 5) && e.erased(5, 5) && e.erased(7, 5) && e.drawn(8, 5) && !e.erased(8, 5) && e.drawn(15, 5));
        CHECK(!e.drawn(5, 5) && !e.drawn(10, 5));
        // W with other things in it: P, S, M, N and so on are ignored and the rest works
        Run m;
        m.feed("S(M1(AH120L100S0))W(I1,P1,S0,M2,N0)P[0,0]V[5,0]");
        CHECK(m.drawn(3, 0));
        // the write mode is kept between strings that go on (0p), and starts over with 1p
        Run keep;
        keep.feed("W(E)", 1);
        keep.feed("P[2,2]V[]", 0);
        CHECK(keep.erased(2, 2));
        keep.feed("P[4,4]V[]", 1);
        CHECK(keep.drawn(4, 4));
        // starting over puts the position at 0,0 (a dot there), and goes on without it for 0p
        Run home;
        home.feed("P[30,30]");
        home.feed("V[]", 0);
        CHECK(home.drawn(30, 30) && home.ink() == 1);
        home.feed("V[]", 1);
        CHECK(home.drawn(0, 0) && home.ink() == 2);
        // 0p goes on from the position, 1p starts at 0,0 with the default colour
        Run pos;
        pos.feed("P[30,30]");
        pos.feed("V[40,30]", 0);
        CHECK(pos.drawn(35, 30));
        pos.feed("V[10,10]", 1);
        CHECK(pos.drawn(5, 5) && pos.drawn(10, 10) && !pos.drawn(20, 20));                // from 0,0, not from 30,30
        Run two;
        two.feed("P[30,30]", 2);
        two.feed("V[40,30]", 2);
        CHECK(two.drawn(35, 30));
        Run three;
        three.feed("P[30,30]", 3);
        three.feed("V[40,30]", 3);
        CHECK(!three.drawn(35, 30) && three.drawn(20, 15));
        // the colour map is kept by a string that starts over (a program sets it once and then starts every string with 1p)
        Run mapkept;
        mapkept.feed("S(M1(AH120L100S0))W(I1)P[0,0]V[1,0]");
        mapkept.feed("W(I1)P[0,2]V[1,2]", 1);
        mapkept.feed("P[0,4]V[1,4]", 1);                                                 // and the colour is the default again: 7, not 1
        CHECK(mapkept.at(0, 2).r > 250 && mapkept.at(0, 0).r > 250);                    // entry 1 is still white
        CHECK(mapkept.at(0, 4).a == 255 && mapkept.at(1, 4).a == 255);
        Run mapall;
        mapall.feed("S(M1(AH120L100S0))");
        mapall.feed("W(I1)P[0,0]V[1,0]", 3);
        CHECK(mapall.at(0, 0).r > 250);
        mapall.state.reset_all();                                                        // a terminal reset puts the map back
        mapall.feed("W(I1)P[0,2]V[1,2]", 0);
        CHECK(mapall.at(0, 2).r < 100 && mapall.at(0, 2).b > 150);
    }
    // ---- S(E)
    {
        Run r;
        r.feed("P[0,0]V[9,0]S(E)P[0,5]V[9,5]");
        CHECK(!r.drawn(3, 0) && r.drawn(3, 5) && r.layer.erase_all);
        Run only;
        only.feed("S(E)");
        CHECK(only.layer.erase_all && only.layer.touched() && only.ink() == 0);
        Run nothing;
        nothing.feed("P[0,0]");
        CHECK(!nothing.layer.touched());
    }
    // ---- what is not understood is skipped
    {
        Run r;
        r.feed("P[10,10]T'Hello, world V[50,50]'P[0,0]V[5,0]");                        // quoted text, with a command inside it
        CHECK(!r.drawn(30, 30) && r.drawn(3, 0));
        Run t;
        t.feed("T(S2,D90)'x'P[0,0]V[5,0]");
        CHECK(t.drawn(3, 0));
        Run load;
        load.feed("L(A1)\"A\"FF00FF00AABB;P[0,0]V[5,0]");                              // loaded characters: hex digits that look like commands
        CHECK(load.drawn(3, 0) && load.ink() == 6);
        Run mac;
        mac.feed("@:A P[0,0]V[50,0] @;P[0,2]V[5,2]@A");                                // a definition is not run
        CHECK(!mac.drawn(30, 0) && mac.drawn(3, 2));
        Run unknown;
        unknown.feed("Q(1,2)[3,4]P[0,0]V[5,0]");
        CHECK(unknown.drawn(3, 0));
        Run report;
        report.feed("R(P)P[0,0]V[5,0]");
        CHECK(report.drawn(3, 0));
        Run size;
        size.feed("S(A[0,0][1299,805])P[0,0]V[5,0]");                                  // the size: coordinates are pixels, nothing to do
        CHECK(size.drawn(3, 0));
        Run hard;
        hard.feed("S(H)S(I0)S(T0)P[0,0]V[5,0]");
        CHECK(hard.drawn(3, 0));
    }
    // ---- off the layer
    {
        Run r(40, 30);
        r.feed("P[-10,10]V[50,10]");                                                    // a line through the whole layer, from outside to outside
        int n = 0;
        for (int x = 0; x < 40; x++) n += r.drawn(x, 10);
        CHECK(n == 40 && r.ink() == 40);
        Run all_out(40, 30);
        all_out.feed("P[100,100]V[200,200]");
        CHECK(all_out.ink() == 0 && !all_out.layer.touched());
        Run huge(40, 30);
        const auto t0 = std::chrono::steady_clock::now();
        huge.feed("P[0,0]V[999999999,999999999]P[-999999999,5]V[999999999,5]C[999999999,0]P[5,5]C[900000,5]F(C[99999999,5])F(V(B)[999999999,0][999999999,999999999](E))");
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ms < 2000);
        CHECK(huge.drawn(0, 0) && huge.drawn(20, 5));
        Run edge(10, 10);
        edge.feed("P[0,0]V[9,9]P[9,0]V[0,9]");
        CHECK(edge.ink() == 20);
        Run none(0, 0);
        none.feed("P[0,0]V[9,9]C[5,5]F(C[5,5])");
        CHECK(none.ink() == 0);
        // the layer used again: clear() empties only what was touched, and all of it
        Run again(50, 50);
        again.feed("P[0,0]V[49,49]W(E)P[0,49]V[49,0]");
        CHECK(again.layer.touched());
        again.layer.clear();
        CHECK(!again.layer.touched() && again.ink() == 0);
        int erased = 0;
        for (unsigned char e : again.layer.erased) erased += e;
        CHECK(erased == 0);
    }
    // ---- the layer on its own
    {
        RegisLayer l;
        CHECK(!l.touched() && l.w == 0 && l.h == 0 && !l.inside(0, 0));
        l.init(10, 6);
        CHECK(l.w == 10 && l.h == 6 && l.px.size() == 60 && l.erased.size() == 60 && !l.touched());
        l.init(-3, 5);
        CHECK(l.w == 0 && l.h == 5 && l.px.empty());
        l.init(10, 6);
        CHECK(l.inside(0, 0) && l.inside(9, 5) && !l.inside(-1, 0) && !l.inside(0, -1) && !l.inside(10, 0) && !l.inside(0, 6) && !l.inside(10, 6));
        l.draw(-1, 0, Pixel{1, 2, 3, 255});
        l.draw(10, 0, Pixel{1, 2, 3, 255});
        l.draw(0, 6, Pixel{1, 2, 3, 255});
        l.erase(-1, -1);
        l.erase(10, 5);
        l.erase(9, 6);
        CHECK(!l.touched());                                                              // none of them counted
        l.draw(2, 3, Pixel{1, 2, 3, 255});
        l.erase(7, 1);
        CHECK(l.touched() && l.x0 == 2 && l.x1 == 7 && l.y0 == 1 && l.y1 == 3);
        CHECK(l.px[3 * 10 + 2].a == 255 && l.erased[1 * 10 + 7] == 1 && l.px[1 * 10 + 7].a == 0);
        l.draw(7, 1, Pixel{9, 9, 9, 255});                                                // drawn over an erased pixel: drawn
        CHECK(l.erased[1 * 10 + 7] == 0 && l.px[1 * 10 + 7].a == 255);
        l.erase(2, 3);                                                                    // erased over a drawn one: erased
        CHECK(l.erased[3 * 10 + 2] == 1 && l.px[3 * 10 + 2].a == 0);
        l.clear();
        CHECK(!l.touched() && l.x1 < l.x0);
        for (const Pixel& p : l.px) CHECK(p.a == 0);
        for (unsigned char e : l.erased) CHECK(e == 0);
        l.erase_all = true;
        CHECK(l.touched());
        l.clear();
        CHECK(!l.erase_all);
        RegisState s;
        s.x = 5; s.erase = true; s.colour = 3;
        s.map[1] = Pixel{1, 2, 3, 255};
        s.reset();
        CHECK(s.x == 0 && s.y == 0 && !s.erase && s.colour == 7);
        CHECK(s.map[1].r == 1 && s.map[1].g == 2 && s.map[1].b == 3);                    // the map is not touched
        s.reset_all();
        CHECK(s.map[1].r != 1 && s.map[1].b > 150);
        CHECK(s.map[0].a == 255 && s.map[15].a == 255 && s.map[15].r == 255 && s.map[1].b > 150);
    }

    // ---- hostile strings
    {
        std::mt19937 rng(11);
        const std::string alphabet = "PVCFWSTL@ ;,()[]'\"+-.0123456789ABCDEGHIMNRXYZpvcfwstl\n\x1b";
        const auto t0 = std::chrono::steady_clock::now();
        long ink = 0;
        for (int trial = 0; trial < 4000; trial++) {
            std::string s;
            const int n = (int)(rng() % 200);
            for (int k = 0; k < n; k++) s += alphabet[rng() % alphabet.size()];
            Run r(60, 40);
            r.feed(s, (int)(rng() % 4));
            r.feed(s, 0);
            ink += r.ink();
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ms < 20000);
        CHECK(ink > 0);
        // an unterminated group, quote and bracket
        Run u;
        u.feed("W(I1P[0,0]V[5,5");
        u.feed("T'never ended");
        u.feed("S(M1(AH");
        u.feed("F(V(B)[1,1][2,2");
        u.feed("@:never ended");
        u.feed(std::string(100000, '('));
        u.feed(std::string(100000, '['));
        u.feed("");
        CHECK(true);
        // very many corners are cut down
        std::string many = "P[0,0]F(V(B)";
        for (int k = 0; k < 20000; k++) many += "[" + std::to_string(k % 50) + "," + std::to_string(k % 30) + "]";
        many += "(E))";
        Run big(60, 40);
        big.feed(many);
        CHECK(true);
    }
    // ---- what vtpen writes comes back as what vtpen draws
#if __has_include("vtpen_regis.h")
    {
        vtpen::Drawing d(300, 200);
        d.set_colour({255, 255, 255});
        d.set_thickness(1);
        d.polyline({{10, 10}, {120, 40}, {60, 90}, {140, 120}});
        d.polygon({{20, 130}, {90, 130}, {90, 190}, {20, 190}});
        d.circle(220, 60, 40);
        d.arc(220, 140, 35, 20, 250);
        d.fill_polygon({{150, 150}, {200, 150}, {200, 195}, {170, 175}});
        d.fill_circle(260, 130, 18);
        vtpen::RegisOptions opt;
        opt.surface_width = 300; opt.surface_height = 200; opt.width = 300; opt.height = 200;
        opt.palette = {vtpen::Rgb{255, 255, 255}};
        vtpen::Regis regis(opt);
        const std::string text = regis.draw(d);
        // the data of the string: after "ESC P 1 p", before "ESC \"
        const size_t from = text.find('p');
        const size_t to = text.rfind("\x1b\\");
        CHECK(from != std::string::npos && to != std::string::npos && from < to);
        Run r(300, 200);
        r.feed(text.substr(from + 1, to - from - 1));
        vtpen::Canvas c(300, 200, d.width(), d.height());
        c.set_edge_levels(1);
        d.draw(c);
        // each pixel of one is on, or next to, a pixel of the other (the two draw a line a pixel apart in places)
        auto on = [&](int x, int y) { return x >= 0 && y >= 0 && x < 300 && y < 200 && c.pixel(x, y) != c.background(); };
        int a = 0, a_near = 0, b = 0, b_near = 0;
        for (int y = 0; y < 200; y++)
            for (int x = 0; x < 300; x++) {
                if (on(x, y)) {
                    a++;
                    bool hit = false;
                    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) hit |= r.drawn(x + dx, y + dy);
                    a_near += hit;
                }
                if (r.drawn(x, y)) {
                    b++;
                    bool hit = false;
                    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) hit |= on(x + dx, y + dy);
                    b_near += hit;
                }
            }
        std::printf("vtpen's drawing: %d pixels drawn by vtpen, %d read from its ReGIS; %d / %d and %d / %d next to each other\n", a, b, a_near, a, b_near, b);
        CHECK(a > 1000 && b > 1000);
        CHECK(a_near >= a * 0.97 && b_near >= b * 0.97);
        CHECK(std::abs(a - b) < a * 0.15);
    }
    // ---- what vtpen writes the second time has no colour map (it was sent once): the colours must still be right
    {
        vtpen::Drawing first(100, 60), second(100, 60);
        first.set_colour({255, 0, 0});  first.line({5, 5}, {90, 5});
        first.set_colour({0, 255, 0});  first.line({5, 10}, {90, 10});
        second.set_colour({255, 0, 0}); second.line({5, 20}, {90, 20});
        second.set_colour({0, 255, 0}); second.line({5, 30}, {90, 30});
        vtpen::RegisOptions opt;
        opt.surface_width = 100; opt.surface_height = 60; opt.width = 100; opt.height = 60;
        vtpen::Regis regis(opt);
        const std::string one = regis.draw(first), two = regis.draw(second);
        CHECK(one.find("S(M") != std::string::npos && two.find("S(M") == std::string::npos);       // the map came the first time only
        auto data = [](const std::string& s) { return s.substr(s.find('p') + 1, s.rfind("\x1b\\") - s.find('p') - 1); };
        Run r(100, 60);
        r.feed(data(one), 1);
        r.feed(data(two), 1);                                                                       // starts over with 1p, as vtpen's strings do
        CHECK(near(r.at(50, 5), 255, 0, 0, 6) && near(r.at(50, 10), 0, 255, 0, 6));
        CHECK(near(r.at(50, 20), 255, 0, 0, 6) && near(r.at(50, 30), 0, 255, 0, 6));
    }
#endif

    if (failures == 0) std::printf("all ReGIS reader tests passed\n");
    return failures ? 1 : 0;
}
