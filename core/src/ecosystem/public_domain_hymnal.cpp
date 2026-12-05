#include "ecosystem/public_domain_hymnal.hpp"

#include <cctype>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace prezent::ecosystem {

namespace {

constexpr const char* kLibraryName = "Public Domain Hymnal";

struct PdSlide {
    const char* label;
    const char* color;
    const char* text;
};

constexpr const char* kVerseColor = "#4F46E5";
constexpr const char* kChorusColor = "#0D9488";

struct PdHymn {
    const char* title;
    const char* author;
    const char* copyright;
    const char* ccli_pd_ref;
    std::vector<PdSlide> slides;
};

// Generated from the Open Hymnal Project by tools/hymnal/build_open_hymnal.py.
struct OhSlide {
    const char* label;
    const char* text;
};

struct OhHymn {
    const char* title;
    const char* author;
    std::vector<OhSlide> slides;
};

const std::vector<OhHymn>& open_hymnal() {
    static const std::vector<OhHymn> kHymns = {
#include "ecosystem/open_hymnal_data.inc"
    };
    return kHymns;
}

// The hymnal before the Open Hymnal set: shorter versions, kept for the hymns that set does not have
// (titles it has, or has under another name, are skipped when seeding).
const std::vector<PdHymn>& builtin_public_domain_hymns() {
    static const std::vector<PdHymn> kHymns = {
        {"Come Thou Fount of Every Blessing", "Robert Robinson (1758)", "Public Domain", "108389", {
            {"Verse 1", "#4F46E5", "Come, Thou Fount of every blessing,\nTune my heart to sing Thy grace;\nStreams of mercy, never ceasing,\nCall for songs of loudest praise."},
            {"Verse 2", "#4F46E5", "Here I raise my Ebenezer;\nHither by Thy help I'm come;\nAnd I hope, by Thy good pleasure,\nSafely to arrive at home."},
            {"Verse 3", "#4F46E5", "O to grace how great a debtor\nDaily I'm constrained to be!\nLet Thy goodness, like a fetter,\nBind my wandering heart to Thee."}
        }},
        {"It Is Well with My Soul", "Horatio G. Spafford (1873)", "Public Domain", "25376", {
            {"Verse 1", "#4F46E5", "When peace, like a river, attendeth my way,\nWhen sorrows like sea billows roll;\nWhatever my lot, Thou hast taught me to say,\nIt is well, it is well with my soul."},
            {"Chorus", "#0D9488", "It is well with my soul,\nIt is well, it is well with my soul."},
            {"Verse 2", "#4F46E5", "My sin, oh, the bliss of this glorious thought!\nMy sin, not in part but the whole,\nIs nailed to the cross, and I bear it no more,\nPraise the Lord, praise the Lord, O my soul!"},
            {"Verse 3", "#4F46E5", "And Lord, haste the day when my faith shall be sight,\nThe clouds be rolled back as a scroll;\nThe trump shall resound, and the Lord shall descend,\nEven so, it is well with my soul."}
        }},
        {"Holy, Holy, Holy! Lord God Almighty", "Reginald Heber (1826)", "Public Domain", "1156", {
            {"Verse 1", "#4F46E5", "Holy, holy, holy! Lord God Almighty!\nEarly in the morning our song shall rise to Thee;\nHoly, holy, holy, merciful and mighty!\nGod in three Persons, blessed Trinity!"},
            {"Verse 2", "#4F46E5", "Holy, holy, holy! All the saints adore Thee,\nCasting down their golden crowns around the glassy sea;\nCherubim and seraphim falling down before Thee,\nWho wert, and art, and evermore shalt be."},
            {"Verse 3", "#4F46E5", "Holy, holy, holy! Though the darkness hide Thee,\nThough the eye of sinful man Thy glory may not see;\nOnly Thou art holy; there is none beside Thee,\nPerfect in power, in love, and purity."}
        }},
        {"Crown Him with Many Crowns", "Matthew Bridges (1851)", "Public Domain", "23938", {
            {"Verse 1", "#4F46E5", "Crown Him with many crowns,\nThe Lamb upon His throne.\nHark! how the heavenly anthem drowns\nAll music but its own."},
            {"Verse 2", "#4F46E5", "Crown Him the Lord of life,\nWho triumphed o'er the grave,\nAnd rose victorious in the strife\nFor those He came to save."},
            {"Verse 3", "#4F46E5", "Crown Him the Lord of love;\nBehold His hands and side,\nRich wounds, yet visible above,\nIn beauty glorified."}
        }},
        {"Blessed Assurance", "Fanny J. Crosby (1873)", "Public Domain", "22324", {
            {"Verse 1", "#4F46E5", "Blessed assurance, Jesus is mine!\nO what a foretaste of glory divine!\nHeir of salvation, purchase of God,\nBorn of His Spirit, washed in His blood."},
            {"Chorus", "#0D9488", "This is my story, this is my song,\nPraising my Savior all the day long;\nThis is my story, this is my song,\nPraising my Savior all the day long."},
            {"Verse 2", "#4F46E5", "Perfect submission, all is at rest,\nI in my Savior am happy and blest,\nWatching and waiting, looking above,\nFilled with His goodness, lost in His love."}
        }},
        {"A Mighty Fortress Is Our God", "Martin Luther (1529)", "Public Domain", "42964", {
            {"Verse 1", "#4F46E5", "A mighty fortress is our God,\nA bulwark never failing;\nOur helper He amid the flood\nOf mortal ills prevailing."},
            {"Verse 2", "#4F46E5", "Did we in our own strength confide,\nOur striving would be losing;\nWere not the right Man on our side,\nThe Man of God's own choosing."},
            {"Verse 3", "#4F46E5", "That word above all earthly powers,\nNo thanks to them, abideth;\nThe Spirit and the gifts are ours\nThrough Him who with us sideth."}
        }},
        {"Joyful, Joyful, We Adore Thee", "Henry van Dyke (1907)", "Public Domain", "25321", {
            {"Verse 1", "#4F46E5", "Joyful, joyful, we adore Thee,\nGod of glory, Lord of love;\nHearts unfold like flowers before Thee,\nOpening to the sun above."},
            {"Verse 2", "#4F46E5", "All Thy works with joy surround Thee,\nEarth and heaven reflect Thy rays,\nStars and angels sing around Thee,\nCenter of unbroken praise."}
        }},
        {"Praise to the Lord, the Almighty", "Joachim Neander (1680)", "Public Domain", "43073", {
            {"Verse 1", "#4F46E5", "Praise to the Lord, the Almighty,\nThe King of creation!\nO my soul, praise Him,\nFor He is thy health and salvation!"},
            {"Verse 2", "#4F46E5", "Praise to the Lord, who o'er all things\nSo wondrously reigneth,\nShelters thee under His wings,\nYea, so gently sustaineth!"}
        }},
        {"What a Friend We Have in Jesus", "Joseph M. Scriven (1855)", "Public Domain", "27714", {
            {"Verse 1", "#4F46E5", "What a friend we have in Jesus,\nAll our sins and griefs to bear!\nWhat a privilege to carry\nEverything to God in prayer!"},
            {"Verse 2", "#4F46E5", "Have we trials and temptations?\nIs there trouble anywhere?\nWe should never be discouraged;\nTake it to the Lord in prayer."}
        }},
        {"Nothing but the Blood", "Robert Lowry (1876)", "Public Domain", "21332", {
            {"Verse 1", "#4F46E5", "What can wash away my sin?\nNothing but the blood of Jesus;\nWhat can make me whole again?\nNothing but the blood of Jesus."},
            {"Chorus", "#0D9488", "Oh! precious is the flow\nThat makes me white as snow;\nNo other fount I know,\nNothing but the blood of Jesus."}
        }},
        {"Rock of Ages", "Augustus M. Toplady (1776)", "Public Domain", "40588", {
            {"Verse 1", "#4F46E5", "Rock of Ages, cleft for me,\nLet me hide myself in Thee;\nLet the water and the blood,\nFrom Thy wounded side which flowed,\nBe of sin the double cure,\nSave from wrath and make me pure."},
            {"Verse 2", "#4F46E5", "Nothing in my hand I bring,\nSimply to the cross I cling;\nNaked, come to Thee for dress;\nHelpless, look to Thee for grace."}
        }},
        {"Turn Your Eyes Upon Jesus", "Helen H. Lemmel (1922)", "Public Domain", "15960", {
            {"Verse 1", "#4F46E5", "O soul, are you weary and troubled?\nNo light in the darkness you see?\nThere's light for a look at the Savior,\nAnd life more abundant and free!"},
            {"Chorus", "#0D9488", "Turn your eyes upon Jesus,\nLook full in His wonderful face,\nAnd the things of earth will grow strangely dim,\nIn the light of His glory and grace."}
        }},
        {"To God Be the Glory", "Fanny J. Crosby (1875)", "Public Domain", "23426", {
            {"Verse 1", "#4F46E5", "To God be the glory, great things He hath done,\nSo loved He the world that He gave us His Son,\nWho yielded His life an atonement for sin,\nAnd opened the life-gate that all may go in."},
            {"Chorus", "#0D9488", "Praise the Lord, praise the Lord,\nLet the earth hear His voice!\nPraise the Lord, praise the Lord,\nLet the people rejoice!"}
        }},
        {"O Worship the King", "Robert Grant (1833)", "Public Domain", "1486", {
            {"Verse 1", "#4F46E5", "O worship the King, all glorious above,\nO gratefully sing His power and His love;\nOur Shield and Defender, the Ancient of Days,\nPavilioned in splendor, and girded with praise."},
            {"Verse 2", "#4F46E5", "O tell of His might, O sing of His grace,\nWhose robe is the light, whose canopy space.\nHis chariots of wrath the deep thunderclouds form,\nAnd dark is His path on the wings of the storm."}
        }},
        {"Fairest Lord Jesus", "Munster Gesangbuch (1677)", "Public Domain", "27800", {
            {"Verse 1", "#4F46E5", "Fairest Lord Jesus, Ruler of all nature,\nO Thou of God and man the Son,\nThee will I cherish, Thee will I honor,\nThou, my soul's glory, joy, and crown."},
            {"Verse 2", "#4F46E5", "Beautiful Savior! Lord of all the nations!\nSon of God and Son of Man!\nGlory and honor, praise, adoration,\nNow and forevermore be Thine."}
        }},
        {"All Creatures of Our God and King", "Francis of Assisi / William H. Draper (1919)", "Public Domain", "3608102", {
            {"Verse 1", "#4F46E5", "All creatures of our God and King,\nLift up your voice and with us sing,\nAlleluia! Alleluia!\nThou burning sun with golden beam,\nThou silver moon with softer gleam!"},
            {"Chorus", "#0D9488", "O praise Him! O praise Him!\nAlleluia! Alleluia! Alleluia!"}
        }},
        {"Jesus Paid It All", "Elvina M. Hall (1865)", "Public Domain", "22331", {
            {"Verse 1", "#4F46E5", "I hear the Savior say,\nThy strength indeed is small,\nChild of weakness, watch and pray,\nFind in Me thine all in all."},
            {"Chorus", "#0D9488", "Jesus paid it all,\nAll to Him I owe;\nSin had left a crimson stain,\nHe washed it white as snow."}
        }},
        {"All Hail the Power of Jesus' Name", "Edward Perronet (1779)", "Public Domain", "25400", {
            {"Verse 1", "#4F46E5", "All hail the power of Jesus' name!\nLet angels prostrate fall;\nBring forth the royal diadem,\nAnd crown Him Lord of all."},
            {"Verse 2", "#4F46E5", "Let every kindred, every tribe\nOn this terrestrial ball,\nTo Him all majesty ascribe,\nAnd crown Him Lord of all."}
        }},
        {"Standing on the Promises", "R. Kelso Carter (1886)", "Public Domain", "31803", {
            {"Verse 1", "#4F46E5", "Standing on the promises of Christ my King,\nThrough eternal ages let His praises ring;\nGlory in the highest, I will shout and sing,\nStanding on the promises of God."},
            {"Chorus", "#0D9488", "Standing, standing,\nStanding on the promises of God my Savior;\nStanding, standing,\nI'm standing on the promises of God."}
        }},
        {"Just As I Am", "Charlotte Elliott (1835)", "Public Domain", "23206", {
            {"Verse 1", "#4F46E5", "Just as I am, without one plea,\nBut that Thy blood was shed for me,\nAnd that Thou bidst me come to Thee,\nO Lamb of God, I come, I come."},
            {"Verse 2", "#4F46E5", "Just as I am, Thou wilt receive,\nWilt welcome, pardon, cleanse, relieve;\nBecause Thy promise I believe,\nO Lamb of God, I come, I come."}
        }},
        {"Doxology (Praise God from Whom All Blessings Flow)", "Thomas Ken (1674)", "Public Domain", "56204", {
            {"Verse 1", "#4F46E5", "Praise God, from whom all blessings flow;\nPraise Him, all creatures here below;\nPraise Him above, ye heavenly host;\nPraise Father, Son, and Holy Ghost. Amen."}
        }},
        {"My Hope Is Built on Nothing Less", "Edward Mote (1834)", "Public Domain", "25417", {
            {"Verse 1", "#4F46E5", "My hope is built on nothing less\nThan Jesus' blood and righteousness;\nI dare not trust the sweetest frame,\nBut wholly lean on Jesus' name."},
            {"Chorus", "#0D9488", "On Christ, the solid Rock, I stand;\nAll other ground is sinking sand,\nAll other ground is sinking sand."}
        }},
        {"Nearer, My God, to Thee", "Sarah F. Adams (1841)", "Public Domain", "41608", {
            {"Verse 1", "#4F46E5", "Nearer, my God, to Thee, nearer to Thee!\nE'en though it be a cross that raiseth me;\nStill all my song shall be:\nNearer, my God, to Thee, nearer to Thee!"}
        }},
        {"I Surrender All", "Judson W. Van DeVenter (1896)", "Public Domain", "23189", {
            {"Verse 1", kVerseColor, "All to Jesus I surrender,\nAll to Him I freely give;\nI will ever love and trust Him,\nIn His presence daily live."},
            {"Chorus", kChorusColor, "I surrender all, I surrender all;\nAll to Thee, my blessed Savior,\nI surrender all."},
            {"Verse 2", kVerseColor, "All to Jesus I surrender,\nHumbly at His feet I bow,\nWorldly pleasures all forsaken;\nTake me, Jesus, take me now."},
            {"Chorus", kChorusColor, "I surrender all, I surrender all;\nAll to Thee, my blessed Savior,\nI surrender all."},
            {"Verse 3", kVerseColor, "All to Jesus I surrender,\nMake me, Savior, wholly Thine;\nLet me feel the Holy Spirit,\nTruly know that Thou art mine."},
            {"Chorus", kChorusColor, "I surrender all, I surrender all;\nAll to Thee, my blessed Savior,\nI surrender all."},
            {"Verse 4", kVerseColor, "All to Jesus I surrender,\nLord, I give myself to Thee;\nFill me with Thy love and power,\nLet Thy blessing fall on me."},
            {"Chorus", kChorusColor, "I surrender all, I surrender all;\nAll to Thee, my blessed Savior,\nI surrender all."},
            {"Verse 5", kVerseColor, "All to Jesus I surrender,\nNow I feel the sacred flame.\nO the joy of full salvation!\nGlory, glory, to His name!"},
            {"Chorus", kChorusColor, "I surrender all, I surrender all;\nAll to Thee, my blessed Savior,\nI surrender all."}
        }},
        {"'Tis So Sweet to Trust in Jesus", "Louisa M. R. Stead (1882)", "Public Domain", "22609", {
            {"Verse 1", kVerseColor, "'Tis so sweet to trust in Jesus,\nJust to take Him at His word;\nJust to rest upon His promise,\nJust to know, \"Thus saith the Lord.\""},
            {"Chorus", kChorusColor, "Jesus, Jesus, how I trust Him!\nHow I've proved Him o'er and o'er!\nJesus, Jesus, precious Jesus!\nO for grace to trust Him more!"},
            {"Verse 2", kVerseColor, "O how sweet to trust in Jesus,\nJust to trust His cleansing blood;\nJust in simple faith to plunge me\n'Neath the healing, cleansing flood!"},
            {"Chorus", kChorusColor, "Jesus, Jesus, how I trust Him!\nHow I've proved Him o'er and o'er!\nJesus, Jesus, precious Jesus!\nO for grace to trust Him more!"},
            {"Verse 3", kVerseColor, "Yes, 'tis sweet to trust in Jesus,\nJust from sin and self to cease;\nJust from Jesus simply taking\nLife and rest, and joy and peace."},
            {"Chorus", kChorusColor, "Jesus, Jesus, how I trust Him!\nHow I've proved Him o'er and o'er!\nJesus, Jesus, precious Jesus!\nO for grace to trust Him more!"},
            {"Verse 4", kVerseColor, "I'm so glad I learned to trust Thee,\nPrecious Jesus, Savior, Friend;\nAnd I know that Thou art with me,\nWilt be with me to the end."},
            {"Chorus", kChorusColor, "Jesus, Jesus, how I trust Him!\nHow I've proved Him o'er and o'er!\nJesus, Jesus, precious Jesus!\nO for grace to trust Him more!"}
        }}
    };
    return kHymns;
}

// "Come Thou Fount Of Every Blessing" and "Come Thou Fount of Every Blessing" are the same hymn.
std::string title_key(std::string_view title) {
    std::string key;
    for (const char c : title) {
        if (std::isalnum(static_cast<unsigned char>(c))) key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return key;
}

} // namespace

int32_t seed_public_domain_hymnal(db::Database& db) {
    // Titles already in the library are skipped, so repeated calls add nothing twice.
    std::unordered_set<std::string> existing;
    for (const auto& item : db.search_library_items("", 1000000)) {
        existing.insert(title_key(item.title));
    }

    int32_t added = 0;
    auto add = [&](const std::string& title, const std::string& author, const std::string& ccli,
                   std::vector<db::SlideInput> slides) {
        if (!existing.insert(title_key(title)).second) return;
        if (db.import_song_item(kLibraryName, title, author, "Public Domain", ccli, "public_domain", slides)) {
            ++added;
        }
    };
    for (const auto& h : open_hymnal()) {
        std::vector<db::SlideInput> slides;
        slides.reserve(h.slides.size());
        for (const auto& s : h.slides) {
            const bool chorus = std::string_view(s.label) == "Chorus";
            slides.push_back(db::SlideInput{s.label, chorus ? kChorusColor : kVerseColor, s.text, "", ""});
        }
        add(h.title, h.author, "", std::move(slides));
    }
    // In the Open Hymnal set under a shorter title.
    existing.insert(title_key("Holy, Holy, Holy! Lord God Almighty"));
    existing.insert(title_key("My Hope Is Built on Nothing Less"));
    for (const auto& h : builtin_public_domain_hymns()) {
        std::vector<db::SlideInput> slides;
        slides.reserve(h.slides.size());
        for (const auto& s : h.slides) {
            slides.push_back(db::SlideInput{s.label, s.color, s.text, "", ""});
        }
        add(h.title, h.author, h.ccli_pd_ref, std::move(slides));
    }
    return added;
}

} // namespace prezent::ecosystem
