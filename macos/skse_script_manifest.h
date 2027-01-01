#ifndef MACBETH_SKSE_SCRIPT_MANIFEST_H
#define MACBETH_SKSE_SCRIPT_MANIFEST_H

#include <CommonCrypto/CommonDigest.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static const struct {
    const char *name;
    const char *sha256;
} kSKSEScriptManifest[60] = {
    { "activemagiceffect.pex", "ecf1a13f4203cca256efe08d1222078aaa4c5a46db77d1cebd8558c32b8bdc8d" },
    { "actor.pex", "e2351e82e64feeeacdda1ab727732715b566785e759f6aea51e5d2f9114ab98b" },
    { "actorbase.pex", "c37a7305af8020aa031fef7f7899226534806f3fc0c8ee5ef69e72826a00e15c" },
    { "actorvalueinfo.pex", "e958acfa1e339eb56573ab6b245cf99da7754577574e2136bc0375d6bbb0a80b" },
    { "alias.pex", "280cf4b003acdda63c0bfb38c3120267632afcb9872a927c364fd47322523a64" },
    { "ammo.pex", "757425afacb55e89b357b1db22d81c30a8006757ed1ee3e369674151d8be2e45" },
    { "apparatus.pex", "bf63e8a11573825137bf029aa215a3428bfab9d636240ee30bcbeac2735df6fe" },
    { "armor.pex", "a370dbf18de6937f93f5e2495411baf7771f0a16da83f7cd457a9dbbab751de8" },
    { "armoraddon.pex", "52a9a839bf7900f011fa1554b4e313ed648b28f7d55af110dafecdf519a82136" },
    { "art.pex", "fa68ffc5c73dc46c7b3e5d8cdb5c17eb2786323ad5f40adc4e4c46bb19dc4031" },
    { "book.pex", "fce17ccaf4647e7aef92d310ee1fe96da4027b3b3a5381e4ed920323687519ee" },
    { "cell.pex", "540384c5adfe8ca0dd3998f1a37238786c0a63b7f1adc0df0c0b8255e46f26a5" },
    { "colorcomponent.pex", "6d178fb358a3a3d277ea4c4bbdbb2ea6c976f7c90f526f3ab6a6ab6a64485b06" },
    { "colorform.pex", "9f7fce445754f3b34d6fc87e8c630ceca27c1d659af4adafb79769f035c58d59" },
    { "combatstyle.pex", "82e0b7848cb7ae369013864acc5f0845a9edf5efcb4c07846cc1b77131b68428" },
    { "constructibleobject.pex", "efdc09b922c72ca3db1d82e63b6a6568eec1eec874d91ca040e996b9ee876d52" },
    { "defaultobjectmanager.pex", "f8a10721f4fb24e250c59e8fb322375037f524f0e13bc376b4fa7e2c670ceed3" },
    { "enchantment.pex", "e86bb76df90f3c886f99ce8767a99b95c3e37d87555fda05f2e5f8b32973ba74" },
    { "equipslot.pex", "732bcf45ec2ad71173f8f6300d051e29149381a60c4964459b0d4c6c3738af45" },
    { "faction.pex", "7c4ac37f1e4c954fc5d29f6e9506eedbbbf9c43afa502c252f04d9d4bba9219e" },
    { "flora.pex", "c010f6bdd49b0c4b690062383cc842d9cadfa87e10552865ea1e5eb7605acb7b" },
    { "form.pex", "57e63c6f23bdcda7ab3b5cb4609ba85519a695d76458c5e859fa887e6adce812" },
    { "formlist.pex", "00916394d87cb8f771c7c8e4b5ec88679b650080635bdc64c9cc3c60e464efe7" },
    { "formtype.pex", "5e95a7735cb8ca395dfc446192ecc7e2b807eaac3c76e7d8247d0bfb3f88cbb3" },
    { "game.pex", "c7b98750a6219c6474c3afd45a05cdf42f6266d1a377d5fe59442bbe77c43a8b" },
    { "gamedata.pex", "cc78b235edb4a2a77b3db78055fa94a14ff96c8147611babb3bbc7c0387a62a5" },
    { "headpart.pex", "73b47b5a341d4abacfb4d015ea6ac719b7ed7b662ec9a10f669b21b0a7d047bf" },
    { "ingredient.pex", "8e4de46faa19295165ef01e386e10f3dd68c90338ae53ad90e82bc4985bc47b2" },
    { "input.pex", "812489a8b6071bdf6af55a6c8f2dba68386b28e9284f59a295addf0b033ba482" },
    { "keyword.pex", "60afbe2049251a8c7c5ea080352666d6b81b580dfce0c42e64c5cea8a5a8fbea" },
    { "leveledactor.pex", "a1a06305e40a131f106ba7a5ec8a84f671f0678514f974ed9af86bbefae1938c" },
    { "leveleditem.pex", "a4645fedadcf9fc0cac0078e3b9d3c59be32711f25a41174efc9f149a1a5cfec" },
    { "leveledspell.pex", "9e4e787f113446473630150ba8f1edbef66e92ccc391c7df40b71a9d0fc72e29" },
    { "magiceffect.pex", "9c55216c2cb81a610fd4023e443870d417511eeced9523d94a824ac86bbf6b63" },
    { "math.pex", "fc104f4684c4150e82173f53130f29a1850dd422c051bca3d75e3472ea0f8e45" },
    { "modevent.pex", "65298e03f6f22cf334a4592dc341acf3815c62cc18b2cb3535772a6c35c0724a" },
    { "netimmerse.pex", "df3a4b3872bc0e216940f42c8ef0f94cc33852ae12ce0755ec33b829040f6d0e" },
    { "objectreference.pex", "ab5afd58defd836002633bbea1fdab78e3c06e001ba66e3f6871453a3e50c0da" },
    { "outfit.pex", "67c9223a7867812d0ee495f13c08c02eba9a418e88c1f150a8f9936b7f4d8932" },
    { "perk.pex", "dad5d3878278e6b6441754b4db64f26d5e9f9508dd52c87444a9b054cc70e026" },
    { "potion.pex", "70387a4e9735cf9a714f21926ea2d1f67cc957cd6f8d294b8fbb838a0670f357" },
    { "quest.pex", "bda9664dac1df245f1d0de0d12d051e0a5d7bfba29f86f928857df666d85c117" },
    { "race.pex", "4dadae0f7f0d01b1f6cb0227c2a8c7681798ac721a199324b75f7932ec90cf05" },
    { "scroll.pex", "adbeee48ae52af85cb29630c9c8e9cc496151f3343a11ae7ecd803b3999f80e7" },
    { "shout.pex", "66b88404948abad6685b15406c212f7883c9956dc5cc418af346a9a4eb4256dc" },
    { "skse.pex", "5b6d95fdc8c3915c97d98fdf0c1612d282f6256078d027f45cb219a8250a636d" },
    { "soulgem.pex", "021aa41dbf8755167f3c5da0149f7aafb497bca1f6020b75ed3901868919ad5d" },
    { "sound.pex", "3871ac235a281097a729bb29e49f646b8f43306c3d10c1c62255697c5a6e1271" },
    { "sounddescriptor.pex", "b566d0a0e442b303cd2c0221bff99d8c20a32674b8c168125f2c86894fbec2b2" },
    { "spawnertask.pex", "7e1e1750f1304f960e7da77795ba1f9791253df662e29e2d54cab9f2815155c9" },
    { "spell.pex", "a106ad0f73aa305441c9d4baa56d66e65e4a444afa6ff0cc6bd7949cd087250e" },
    { "stringutil.pex", "3e370940a19bb236baf3b8b5884eab14d4ef7abc54fc20cf1cf6b34353b90015" },
    { "textureset.pex", "612c82c8f662f35051a6db60edf923109ef454cf75448899fcf4007e21dfbf2a" },
    { "treeobject.pex", "ba5862d9403213ab6e13a464a6ad8e73692e827fd94a5b235da4750571dcd228" },
    { "ui.pex", "3098623497149fe7d32cfc3ed2a5d24fc3a0519c5d0343d433524e301095a9c2" },
    { "uicallback.pex", "6dc6b40bc9fb79c4e8ed2c50b429beaa87c5fe46eaf3c4bf219ddddb918c0b90" },
    { "utility.pex", "c560a6245fd29418dc87cdbef4326872888732ba5f2610afe1758b563630a7f4" },
    { "weapon.pex", "1b0cfa0d856e354c59f42de24df901c255c69048ed065515af8f4efa208eca5d" },
    { "weather.pex", "9a6cbcf1e4be223cfd9a65c0ad69a2e1f7d432a7737363d07eb90f89d17b41b0" },
    { "wornobject.pex", "08b0052fa61cea871f44edeec06924e2d9e4aa5b77d97c8a27f10cd6e198954f" },
};

static inline int skse_validate_scripts_dir(const char *root, char *err, size_t errlen) {
    if (err && errlen) err[0] = '\0';
    if (!root || !root[0]) {
        if (err && errlen) snprintf(err, errlen, "empty scripts root path");
        return 0;
    }
    struct stat st;
    if (lstat(root, &st) != 0 || !S_ISDIR(st.st_mode)) {
        if (err && errlen) snprintf(err, errlen, "missing, non-directory or symlink root");
        return 0;
    }
    char scripts_dir[PATH_MAX];
    int n = snprintf(scripts_dir, sizeof(scripts_dir), "%s/scripts", root);
    if (n < 0 || (size_t)n >= sizeof(scripts_dir)) {
        if (err && errlen) snprintf(err, errlen, "scripts path too long");
        return 0;
    }
    if (lstat(scripts_dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        if (err && errlen) snprintf(err, errlen, "missing, non-directory or symlink scripts dir");
        return 0;
    }
    for (size_t i = 0; i < sizeof(kSKSEScriptManifest) / sizeof(kSKSEScriptManifest[0]); i++) {
        const char *name = kSKSEScriptManifest[i].name;
        char path[PATH_MAX];
        n = snprintf(path, sizeof(path), "%s/%s", scripts_dir, name);
        if (n < 0 || (size_t)n >= sizeof(path)) {
            if (err && errlen) snprintf(err, errlen, "path too long: %s", name);
            return 0;
        }
        if (lstat(path, &st) != 0) {
            if (err && errlen) snprintf(err, errlen, "missing %s", name);
            return 0;
        }
        if (!S_ISREG(st.st_mode)) {
            if (err && errlen) snprintf(err, errlen, "symlink or non-regular %s", name);
            return 0;
        }
        if (st.st_size <= 0) {
            if (err && errlen) snprintf(err, errlen, "empty %s", name);
            return 0;
        }
        FILE *f = fopen(path, "rb");
        if (!f) {
            if (err && errlen) snprintf(err, errlen, "unreadable %s", name);
            return 0;
        }
        CC_SHA256_CTX ctx;
        CC_SHA256_Init(&ctx);
        unsigned char buf[65536];
        size_t got;
        int failed = 0;
        while ((got = fread(buf, 1, sizeof(buf), f)) > 0)
            CC_SHA256_Update(&ctx, buf, (CC_LONG)got);
        if (ferror(f)) failed = 1;
        fclose(f);
        if (failed) {
            if (err && errlen) snprintf(err, errlen, "read error %s", name);
            return 0;
        }
        unsigned char digest[CC_SHA256_DIGEST_LENGTH];
        CC_SHA256_Final(digest, &ctx);
        char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
        for (int j = 0; j < CC_SHA256_DIGEST_LENGTH; j++)
            snprintf(hex + j * 2, 3, "%02x", digest[j]);
        if (strcmp(hex, kSKSEScriptManifest[i].sha256) != 0) {
            if (err && errlen) snprintf(err, errlen, "checksum mismatch %s", name);
            return 0;
        }
    }
    if (err && errlen) err[0] = '\0';
    return 1;
}

#endif
