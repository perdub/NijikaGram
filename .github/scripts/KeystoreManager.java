import java.io.File;
import java.io.FileWriter;
import java.security.KeyStore;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.List;

public class KeystoreManager {
    public static void main(String[] args) {
        if (args.length < 5) {
            System.err.println("Usage: KeystoreManager <keystore_path> <store_pass> <key_alias> <key_pass> <output_env_file>");
            System.exit(1);
        }

        String ksPath = args[0];
        String rawStorePass = args[1];
        String rawAlias = args[2];
        String rawKeyPass = args[3];
        String outputEnvFile = args[4];

        File ksFile = new File(ksPath);
        if (!ksFile.exists() || ksFile.length() == 0) {
            System.out.println("KEYSTORE_EMPTY_OR_NOT_FOUND");
            System.exit(2);
        }

        List<String> storePassCandidates = new ArrayList<>();
        addVariants(storePassCandidates, rawStorePass);
        addVariants(storePassCandidates, rawKeyPass);

        KeyStore ks = null;
        String workingStorePass = null;

        for (String sp : storePassCandidates) {
            try {
                KeyStore candidateKs = KeyStore.getInstance(ksFile, sp.toCharArray());
                ks = candidateKs;
                workingStorePass = sp;
                break;
            } catch (Exception ignored) {}
        }

        if (ks == null) {
            System.out.println("COULD_NOT_OPEN_KEYSTORE_WITH_ANY_PASSWORD");
            System.exit(3);
        }

        System.out.println("Keystore opened successfully.");

        List<String> keyPassCandidates = new ArrayList<>();
        addVariants(keyPassCandidates, rawKeyPass);
        addVariants(keyPassCandidates, rawStorePass);
        addVariants(keyPassCandidates, workingStorePass);
        keyPassCandidates.add("android");
        keyPassCandidates.add("");

        String workingAlias = null;
        String workingKeyPass = null;

        try {
            List<String> aliasList = new ArrayList<>();
            if (rawAlias != null && !rawAlias.isEmpty() && ks.containsAlias(rawAlias)) {
                aliasList.add(rawAlias);
            }
            Enumeration<String> allAliases = ks.aliases();
            while (allAliases.hasMoreElements()) {
                String a = allAliases.nextElement();
                if (!aliasList.contains(a)) {
                    aliasList.add(a);
                }
            }

            for (String alias : aliasList) {
                if (ks.isKeyEntry(alias)) {
                    for (String kp : keyPassCandidates) {
                        try {
                            java.security.Key k = ks.getKey(alias, kp.toCharArray());
                            if (k != null) {
                                workingAlias = alias;
                                workingKeyPass = kp;
                                break;
                            }
                        } catch (Exception ignored) {}
                    }
                    if (workingAlias != null) break;
                }
            }
        } catch (Exception e) {
            System.out.println("Error iterating aliases: " + e.getMessage());
        }

        if (workingAlias != null && workingKeyPass != null) {
            System.out.println("Unlocked key for alias: " + workingAlias);
            try (FileWriter fw = new FileWriter(outputEnvFile)) {
                fw.write("SIGNING_STORE_PASS=\"" + escape(workingStorePass) + "\"\n");
                fw.write("SIGNING_ALIAS=\"" + escape(workingAlias) + "\"\n");
                fw.write("SIGNING_KEY_PASS=\"" + escape(workingKeyPass) + "\"\n");
                fw.write("KEYSTORE_STATUS=OK\n");
            } catch (Exception e) {
                System.exit(4);
            }
            System.exit(0);
        } else {
            System.out.println("Could not unlock private key with available password candidates.");
            try (FileWriter fw = new FileWriter(outputEnvFile)) {
                fw.write("KEYSTORE_STATUS=FAILED\n");
            } catch (Exception ignored) {}
            System.exit(5);
        }
    }

    private static void addVariants(List<String> list, String val) {
        if (val == null) return;
        if (!list.contains(val)) list.add(val);
        String stripped = val.replaceAll("^[\"']|[\"']$", "").trim();
        if (!list.contains(stripped)) list.add(stripped);
    }

    private static String escape(String s) {
        return s.replace("\\", "\\\\").replace("\"", "\\\"").replace("$", "\\$");
    }
}
