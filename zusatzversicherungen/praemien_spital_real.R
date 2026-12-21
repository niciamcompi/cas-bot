library(tidyverse)

# Pfad und Quelle
pfad <- "zusatzversicherungen"
url_guide <- "https://www.insurance-guide.ch/de/spitalzusatzversicherung"

# Tarif 2027, Mann, PLZ 8001 Zürich, ohne Spitalfranchise, ohne Unfall,
# abgefragt am 08.12.2026
praemien_2027 <- tribble(
  ~kasse, ~produkt, ~stufe, ~a30, ~a45, ~a60,
  "SWICA", "Hospita Halbprivat", "halbprivat", 108.60, 138.00, 312.60,
  "SWICA", "Hospita Privat", "privat", 198.60, 252.40, 571.70,
  "Sanitas", "Hospital Extra Liberty", "halbprivat", 56.95, 80.95, 179.95,
  "Sanitas", "Hospital Top Liberty", "privat", 76.40, 118.40, 286.80,
  "Visana", "Spital Halbprivat", "halbprivat", 98.15, 99.55, 197.95,
  "Visana", "Spital Privat Europa", "privat", 149.35, 180.70, 414.80,
  "KPT", "Spital Halbprivat", "halbprivat", 64.70, 124.30, 219.50,
  "KPT", "Spital Privat", "privat", 76.10, 165.50, 293.00
) |>
  pivot_longer(
    starts_with("a"),
    names_to = "alter",
    names_prefix = "a",
    names_transform = as.integer,
    values_to = "praemie_monat_chf"
  ) |>
  mutate(
    kanton = "ZH",
    plz = "8001",
    geschlecht = "Mann",
    bemerkung = if_else(
      produkt == "Hospital Top Liberty",
      "nach variablem Rabatt",
      ""
    ),
    tarifjahr = 2027L,
    abfrage = "2026-12-08",
    quelle = url_guide
  )

# Marktspannen aller erfassten Anbieter, gleiches Profil
spannen_2027 <- tribble(
  ~stufe, ~alter, ~min_chf, ~max_chf,
  "allgemein", 30L, 1, 8,
  "flexibel", 30L, 15, 55,
  "halbprivat", 30L, 55, 110,
  "privat", 30L, 75, 200,
  "allgemein", 45L, 1, 9,
  "flexibel", 45L, 25, 70,
  "halbprivat", 45L, 80, 140,
  "privat", 45L, 115, 255,
  "allgemein", 60L, 3, 16,
  "flexibel", 60L, 50, 130,
  "halbprivat", 60L, 175, 315,
  "privat", 60L, 285, 575
) |>
  mutate(
    kanton = "ZH",
    plz = "8001",
    geschlecht = "Mann",
    tarifjahr = 2027L,
    abfrage = "2026-12-08",
    quelle = url_guide
  )

if (any(praemien_2027$praemie_monat_chf < 0)) {
  stop("Negative Prämien in den Daten 2027")
}

write_csv(praemien_2027, file.path(pfad, "praemien_spital_2027.csv"))
write_csv(spannen_2027, file.path(pfad, "praemien_spital_2027_spannen.csv"))

# KPT-Vergleich: gleiche Stufe und gleiches Alter (KPT = 100)
vergleich_kpt <- praemien_2027 |>
  filter(kasse != "KPT") |>
  inner_join(
    praemien_2027 |>
      filter(kasse == "KPT") |>
      select(
        stufe, alter,
        kpt_referenz = produkt,
        praemie_kpt = praemie_monat_chf
      ),
    by = c("stufe", "alter")
  ) |>
  mutate(
    differenz_chf = round(praemie_monat_chf - praemie_kpt, 2),
    index_kpt = round(praemie_monat_chf / praemie_kpt * 100, 1)
  ) |>
  select(
    kasse, produkt, stufe, kpt_referenz, alter, praemie_monat_chf,
    praemie_kpt, differenz_chf, index_kpt
  )

write_csv(vergleich_kpt, file.path(pfad, "vergleich_kpt_spital_2027.csv"))

# Übersichten
praemien_2027 |>
  select(stufe, kasse, produkt, alter, praemie_monat_chf) |>
  pivot_wider(names_from = alter, values_from = praemie_monat_chf) |>
  arrange(stufe, kasse) |>
  print()

vergleich_kpt |>
  select(stufe, kasse, alter, index_kpt) |>
  pivot_wider(names_from = alter, values_from = index_kpt) |>
  arrange(stufe, kasse) |>
  print()
